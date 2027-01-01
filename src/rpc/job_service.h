#pragma once

#include "coordinator.grpc.pb.h"

#include <cstdio>
#include <memory>
#include <cstdint>
#include <mutex>
#include <random>
#include <unordered_map>

namespace encoding::rpc {
namespace api = videoencoder::v1;

class JobService final : public api::CoordinatorService::Service {
public:
    grpc::Status Ping(grpc::ServerContext*, const api::PingRequest*,
                      api::PingResponse* response) override {
        response->set_message("pong");
        return grpc::Status::OK;
    }

    grpc::Status SubmitJob(grpc::ServerContext*, const api::SubmitJobRequest* request,
                           api::JobStatus* response) override {
        // Other clients can call the service directly, bypassing the CLI parser.
        if (request->codec() != "h264")
            return {grpc::StatusCode::INVALID_ARGUMENT, "Unsupported codec. Choose h264."};
        const auto& resolution = request->resolution();
        if (resolution != "360p" && resolution != "720p" && resolution != "1080p")
            return {grpc::StatusCode::INVALID_ARGUMENT, "Choose 360p, 720p, or 1080p."};
        if (!request->chunk_duration_seconds())
            return {grpc::StatusCode::INVALID_ARGUMENT, "Chunk duration must be positive."};

        // Allocate and insert under one lock so simultaneous submissions have
        // distinct IDs. The prefix reduces accidental ID reuse after a restart.
        std::lock_guard lock(mutex_);
        const auto id = prefix_ + std::to_string(next_id_++);
        response->set_job_id(id);
        response->set_state(api::PENDING);
        *response->mutable_settings() = *request;
        jobs_.emplace(id, Job{*response, {}});
        return grpc::Status::OK;
    }

    grpc::Status GetJobStatus(grpc::ServerContext*, const api::GetJobStatusRequest* request,
                              api::JobStatus* response) override {
        if (request->job_id().empty())
            return {grpc::StatusCode::INVALID_ARGUMENT, "Job ID is required."};
        std::lock_guard lock(mutex_);
        const auto found = jobs_.find(request->job_id());
        if (found == jobs_.end())
            return {grpc::StatusCode::NOT_FOUND, "Job not found."};
        *response = found->second.status;  // Return a snapshot without exposing the map.
        return grpc::Status::OK;
    }

    grpc::Status UploadVideo(grpc::ServerContext* context,
                             grpc::ServerReader<api::UploadRequest>* reader,
                             api::JobStatus* response) override {
        api::UploadRequest message;
        if (!reader->Read(&message) || !message.has_metadata() ||
            message.metadata().job_id().empty() || !message.metadata().size_bytes()) {
            return {grpc::INVALID_ARGUMENT, "Send job ID and positive file size first."};
        }
        const auto id = message.metadata().job_id();
        const auto expected = message.metadata().size_bytes();
        {
            // Claim the job atomically, then release the lock for network and disk I/O.
            std::lock_guard lock(mutex_);
            auto found = jobs_.find(id);
            if (found == jobs_.end()) return {grpc::NOT_FOUND, "Job not found."};
            auto& job = found->second.status;
            if (job.state() != api::PENDING)
                return {grpc::FAILED_PRECONDITION, "Job is already uploading or ready."};
            job.set_state(api::UPLOADING);
        }
        UploadClaim claim{*this, id};
        // The anonymous file disappears on close. Only a completed upload transfers
        // ownership to the job, so failed streams never expose a partial input.
        std::shared_ptr<std::FILE> file(std::tmpfile(), std::fclose);
        if (!file) return {grpc::INTERNAL, "Cannot create temporary input."};
        std::uint64_t received = 0;
        while (reader->Read(&message)) {
            const auto& block = message.data();
            if (!message.has_data() || block.empty() || block.size() > 65536 ||
                block.size() > expected - received) {
                return {grpc::INVALID_ARGUMENT, "Unexpected block or invalid block size."};
            }
            if (std::fwrite(block.data(), 1, block.size(), file.get()) != block.size())
                return {grpc::INTERNAL, "Cannot write input."};
            received += block.size();
        }
        if (context->IsCancelled()) return {grpc::CANCELLED, "Upload interrupted."};
        if (received != expected) return {grpc::INVALID_ARGUMENT, "Incomplete upload."};
        if (std::fflush(file.get()) != 0 || std::fseek(file.get(), 0, SEEK_SET) != 0)
            return {grpc::INTERNAL, "Cannot finalize input."};

        std::lock_guard lock(mutex_);
        if (context->IsCancelled()) return {grpc::CANCELLED, "Upload interrupted."};
        auto& job = jobs_.at(id);
        job.input = std::move(file);
        job.status.set_input_bytes(received);
        job.status.set_state(api::READY);
        claim.committed = true;
        *response = job.status;
        return grpc::Status::OK;
    }

    // Keep the file alive while a local consumer reads it outside the registry lock.
    std::shared_ptr<std::FILE> input_for(const std::string& id) {
        std::lock_guard lock(mutex_);
        return jobs_.at(id).input;
    }

private:
    struct Job {
        api::JobStatus status;
        std::shared_ptr<std::FILE> input;
    };

    struct UploadClaim {
        JobService& service;
        const std::string& id;
        bool committed = false;

        ~UploadClaim() {
            if (!committed) {
                std::lock_guard lock(service.mutex_);
                service.jobs_.at(id).status.set_state(api::PENDING);
            }
        }
    };

    const std::string prefix_ = "job-" + std::to_string(std::random_device{}()) + "-";
    std::mutex mutex_;
    std::uint64_t next_id_ = 1;
    std::unordered_map<std::string, Job> jobs_;
};
}  // namespace encoding::rpc
