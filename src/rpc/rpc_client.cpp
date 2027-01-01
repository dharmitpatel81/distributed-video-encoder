#include "rpc_client.h"
#include "port.h"
#include "upload.h"
#include "coordinator.grpc.pb.h"

#include <chrono>
#include <grpcpp/grpcpp.h>
#include <iostream>
#include <set>

namespace {
namespace api = videoencoder::v1;

int report_error(std::string_view operation, const grpc::Status& status) {
    std::cerr << operation << " failed (gRPC status " << status.error_code()
              << "): " << status.error_message() << '\n';
    return 1;
}
}  // namespace

int run_rpc_client(int argc, char* argv[]) {
    try {
        const std::string_view command = argv[1];
        api::SubmitJobRequest settings;
        settings.set_codec("h264");
        settings.set_resolution("360p");
        settings.set_chunk_duration_seconds(10);
        api::GetJobStatusRequest lookup;
        int first = 2;
        if (command == "status" || command == "upload") {
            if (argc < 3 || !*argv[2] || std::string_view(argv[2]).starts_with("--"))
                throw std::invalid_argument("Expected a job ID.");
            lookup.set_job_id(argv[2]);
            first = 3;
            if (command == "upload") {
                if (argc < 4 || !*argv[3] || std::string_view(argv[3]) == "--port")
                    throw std::invalid_argument("Expected upload <job-id> <input-path> [--port N]");
                first = 4;
            }
        }

        std::string address = encoding::rpc::endpoint();
        std::set<std::string_view> seen;
        for (int i = first; i < argc; i += 2) {
            const std::string_view flag = argv[i];
            if (!seen.insert(flag).second)
                throw std::invalid_argument("Duplicate option: " + std::string(flag));
            if (i + 1 >= argc || !*argv[i + 1] || std::string_view(argv[i + 1]).starts_with("--"))
                throw std::invalid_argument("Missing value for " + std::string(flag));
            if (flag == "--port") {
                address = encoding::rpc::endpoint(argv[i + 1]);
            } else if (command == "submit" && flag == "--codec") {
                settings.set_codec(argv[i + 1]);
            } else if (command == "submit" && flag == "--resolution") {
                settings.set_resolution(argv[i + 1]);
            } else if (command == "submit" && flag == "--chunk-duration") {
                const std::string_view value = argv[i + 1];
                std::uint32_t seconds = 0;
                const auto end = value.data() + value.size();
                const auto parsed = std::from_chars(value.data(), end, seconds);
                if (parsed.ec != std::errc{} || parsed.ptr != end || seconds == 0)
                    throw std::invalid_argument("Chunk duration must be a positive integer.");
                settings.set_chunk_duration_seconds(seconds);
            } else {
                throw std::invalid_argument("Unknown option: " + std::string(flag));
            }
        }

        auto channel = grpc::CreateChannel(address, grpc::InsecureChannelCredentials());
        auto stub = api::CoordinatorService::NewStub(channel);
        grpc::ClientContext context;
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(3));
        if (command == "ping") {
            api::PingResponse response;
            const auto status = stub->Ping(&context, api::PingRequest{}, &response);
            if (!status.ok()) return report_error("Ping", status);
            std::cout << "Coordinator " << address << " replied: " << response.message() << '\n';
            return 0;
        }

        api::JobStatus job;
        grpc::Status status;
        if (command == "upload")
            status = encoding::rpc::upload(*stub, lookup.job_id(), argv[3], job);
        else if (command == "submit")
            status = stub->SubmitJob(&context, settings, &job);
        else
            status = stub->GetJobStatus(&context, lookup, &job);
        if (!status.ok()) return report_error(command, status);
        std::cout << "Job ID: " << job.job_id() << "\nState: " << api::JobState_Name(job.state())
                  << "\nCompleted tasks: " << job.completed_tasks() << " of " << job.total_tasks()
                  << "\nInput bytes: " << job.input_bytes()
                  << "\nCodec: " << job.settings().codec()
                  << "\nResolution: " << job.settings().resolution()
                  << "\nChunk duration: " << job.settings().chunk_duration_seconds() << " seconds\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
