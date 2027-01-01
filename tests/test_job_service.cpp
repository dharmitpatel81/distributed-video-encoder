#include "job_service.h"
#include <grpcpp/grpcpp.h>
#include <cassert>
#include <chrono>
#include <set>
#include <thread>
#include <vector>

namespace api = videoencoder::v1;

int main() {
    // Use real generated stubs and gRPC dispatch without opening a TCP socket.
    encoding::rpc::JobService service;
    grpc::ServerBuilder builder;
    builder.RegisterService(&service);
    auto server = builder.BuildAndStart();
    assert(server);
    auto stub = api::CoordinatorService::NewStub(server->InProcessChannel({}));
    auto submit = [&](const api::SubmitJobRequest& request, api::JobStatus& job) {
        grpc::ClientContext context;
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(5));
        return stub->SubmitJob(&context, request, &job);
    };
    auto lookup = [&](const std::string& id, api::JobStatus& job) {
        grpc::ClientContext context;
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(5));
        api::GetJobStatusRequest request;
        request.set_job_id(id);
        return stub->GetJobStatus(&context, request, &job);
    };

    api::JobStatus result;
    assert(lookup("", result).error_code() == grpc::INVALID_ARGUMENT);
    assert(lookup("missing", result).error_code() == grpc::NOT_FOUND);
    api::SubmitJobRequest invalid;
    invalid.set_codec("av1");
    invalid.set_resolution("720p");
    invalid.set_chunk_duration_seconds(10);
    assert(submit(invalid, result).error_code() == grpc::INVALID_ARGUMENT);
    invalid.set_codec("h264");
    invalid.set_resolution("4k");
    assert(submit(invalid, result).error_code() == grpc::INVALID_ARGUMENT);
    invalid.set_resolution("360p");
    invalid.set_chunk_duration_seconds(0);
    assert(submit(invalid, result).error_code() == grpc::INVALID_ARGUMENT);

    std::vector<std::string> ids(12);
    std::vector<std::jthread> clients;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        clients.emplace_back([&, i] {
            api::SubmitJobRequest request;
            request.set_codec("h264");
            request.set_resolution(i % 2 ? "720p" : "1080p");
            request.set_chunk_duration_seconds(i + 1);
            api::JobStatus created;
            assert(submit(request, created).ok());
            ids[i] = created.job_id();
            assert(!ids[i].empty());
        });
    }
    clients.clear();
    assert(std::set<std::string>(ids.begin(), ids.end()).size() == ids.size());
    for (std::size_t i = 0; i < ids.size(); ++i) {
        assert(lookup(ids[i], result).ok());
        assert(result.job_id() == ids[i] && result.state() == api::PENDING);
        assert(result.completed_tasks() == 0 && result.total_tasks() == 0);
        assert(result.settings().codec() == "h264");
        assert(result.settings().resolution() == (i % 2 ? "720p" : "1080p"));
        assert(result.settings().chunk_duration_seconds() == i + 1);
    }
    server->Shutdown();
}
