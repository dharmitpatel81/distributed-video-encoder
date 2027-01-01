#pragma once

#include "coordinator.grpc.pb.h"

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
        jobs_.emplace(id, *response);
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
        *response = found->second;  // Return a snapshot without exposing the map.
        return grpc::Status::OK;
    }

private:
    const std::string prefix_ = "job-" + std::to_string(std::random_device{}()) + "-";
    std::mutex mutex_;
    std::uint64_t next_id_ = 1;
    std::unordered_map<std::string, api::JobStatus> jobs_;
};
}  // namespace encoding::rpc
