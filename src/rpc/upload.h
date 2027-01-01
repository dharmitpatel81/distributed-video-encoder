#pragma once

#include "coordinator.grpc.pb.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>

namespace encoding::rpc {
inline grpc::Status upload(videoencoder::v1::CoordinatorService::Stub& stub,
                           const std::string& id, const std::filesystem::path& path,
                           videoencoder::v1::JobStatus& response) {
    if (!std::filesystem::is_regular_file(path))
        return {grpc::INVALID_ARGUMENT, "Input must be a regular file."};
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size <= 0) return {grpc::INVALID_ARGUMENT, "Cannot read input or file is empty."};
    input.seekg(0);

    grpc::ClientContext context;
    context.set_deadline(std::chrono::system_clock::now() + std::chrono::minutes(30));
    auto writer = stub.UploadVideo(&context, &response);
    videoencoder::v1::UploadRequest request;
    request.mutable_metadata()->set_job_id(id);
    request.mutable_metadata()->set_size_bytes(static_cast<std::uint64_t>(size));
    bool writable = writer->Write(request);

    // A short final read can still contain valid bytes. Never send unused space.
    std::array<char, 64 * 1024> buffer;
    while (writable && input) {
        input.read(buffer.data(), buffer.size());
        if (input.gcount() == 0) break;
        request.set_data(buffer.data(), input.gcount());
        writable = writer->Write(request);
    }
    if (input.bad() || (input.fail() && !input.eof())) {
        context.TryCancel();
        writer->Finish();
        return {grpc::INTERNAL, "Error reading upload input."};
    }
    if (writable) writer->WritesDone();
    // Finish returns the server's reason even when it rejected an early write.
    return writer->Finish();
}
}  // namespace encoding::rpc
