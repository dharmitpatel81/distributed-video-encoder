#include "job_service.h"
#include "upload.h"
#include <cstdlib>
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
    const auto& id = ids.front();
    auto metadata = [](const std::string& job, std::uint64_t size) {
        api::UploadRequest request;
        request.mutable_metadata()->set_job_id(job);
        request.mutable_metadata()->set_size_bytes(size);
        return request;
    };
    auto data = [](std::size_t size) {
        api::UploadRequest request;
        request.set_data(std::string(size, 'x'));
        return request;
    };
    auto send = [&](std::vector<api::UploadRequest> messages) {
        grpc::ClientContext context;
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(3));
        api::JobStatus response;
        auto writer = stub->UploadVideo(&context, &response);
        for (const auto& message : messages) {
            if (!writer->Write(message)) break;
        }
        writer->WritesDone();
        return writer->Finish().error_code();
    };
    assert(send({metadata("missing", 1)}) == grpc::NOT_FOUND);
    assert(send({data(1)}) == grpc::INVALID_ARGUMENT);
    assert(send({metadata(id, 0)}) == grpc::INVALID_ARGUMENT);
    assert(send({metadata(id, 2), data(1)}) == grpc::INVALID_ARGUMENT);
    assert(send({metadata(id, 1), data(2)}) == grpc::INVALID_ARGUMENT);
    assert(send({metadata(id, 65537), data(65537)}) == grpc::INVALID_ARGUMENT);
    assert(send({metadata(id, 1), metadata(id, 1)}) == grpc::INVALID_ARGUMENT);
    assert(!service.input_for(id));

    // Hold a stream open to make the competing submission deterministic.
    auto wait_for = [&](api::JobState state) {
        for (int i = 0; i < 200; ++i) {
            assert(lookup(id, result).ok());
            if (result.state() == state) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        assert(false);
    };
    grpc::ClientContext context;
    api::JobStatus response;
    auto writer = stub->UploadVideo(&context, &response);
    assert(writer->Write(metadata(id, 100)));
    assert(writer->Write(data(50)));
    wait_for(api::UPLOADING);
    assert(send({metadata(id, 1), data(1)}) == grpc::FAILED_PRECONDITION);
    assert(send({metadata(ids[1], 1), data(1)}) == grpc::OK);
    assert(!service.input_for(id));
    context.TryCancel();
    assert(!writer->Finish().ok());
    wait_for(api::PENDING);
    assert(!service.input_for(id));

    // Retry through the same upload function used by the CLI. Include embedded
    // zeroes, two full blocks and a short tail to catch byte-count mistakes.
    std::string pattern = (std::filesystem::temp_directory_path() / "upload-XXXXXX").string();
    assert(::mkdtemp(pattern.data()));
    auto path = std::filesystem::path(pattern) / "test input.mp4";
    std::string bytes(2 * 65536 + 17, ' ');
    for (std::size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<char>(i % 251);
    std::ofstream(path, std::ios::binary).write(bytes.data(), bytes.size());
    assert(encoding::rpc::upload(*stub, id, path, response).ok());
    std::filesystem::remove_all(pattern);
    assert(response.state() == api::READY && response.input_bytes() == bytes.size());
    assert(lookup(id, result).ok() && result.state() == api::READY);
    assert(send({metadata(id, 1), data(1)}) == grpc::FAILED_PRECONDITION);
    auto file = service.input_for(id);
    std::string stored(bytes.size(), ' ');
    assert(file && std::fread(stored.data(), 1, stored.size(), file.get()) == bytes.size());
    assert(stored == bytes && std::fgetc(file.get()) == EOF);
    server->Shutdown();
}
