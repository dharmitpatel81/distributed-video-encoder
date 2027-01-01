#include "ping_client.h"
#include "port.h"
#include "coordinator.grpc.pb.h"

#include <chrono>
#include <grpcpp/grpcpp.h>
#include <iostream>

int ping_coordinator(int argc, char* argv[]) {
    try {
        const auto address = encoding::rpc::endpoint(argc, argv, 2, false);
        auto channel = grpc::CreateChannel(address, grpc::InsecureChannelCredentials());
        auto stub = videoencoder::v1::CoordinatorService::NewStub(channel);
        grpc::ClientContext context;
        // Connection or response failure must not leave the CLI waiting forever.
        context.set_deadline(std::chrono::system_clock::now() + std::chrono::seconds(3));
        videoencoder::v1::PingRequest request;
        videoencoder::v1::PingResponse response;
        const auto status = stub->Ping(&context, request, &response);
        if (!status.ok()) {
            std::cerr << "Ping failed (gRPC status " << status.error_code()
                      << "): " << status.error_message() << '\n';
            return 1;
        }
        std::cout << "Coordinator " << address << " replied: " << response.message() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
