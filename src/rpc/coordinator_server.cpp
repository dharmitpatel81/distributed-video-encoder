#include "port.h"
#include "coordinator.grpc.pb.h"

#include <grpcpp/grpcpp.h>
#include <iostream>
#include <memory>
#include <string_view>

namespace {
class PingService final : public videoencoder::v1::CoordinatorService::Service {
    grpc::Status Ping(grpc::ServerContext*, const videoencoder::v1::PingRequest*,
                      videoencoder::v1::PingResponse* response) override {
        response->set_message("pong");
        return grpc::Status::OK;
    }
};
}  // namespace

int main(int argc, char* argv[]) {
    if (argc == 2 && std::string_view{argv[1]} == "--help") {
        std::cout << "Usage: video-coordinator [--port 0..65535]\n"
                  << "Local Ping demo; default 127.0.0.1:50051. Stop with Ctrl+C.\n";
        return 0;
    }
    try {
        const auto address = encoding::rpc::endpoint(argc, argv, 1, true);
        PingService service;  // Must outlive the server that references it.
        grpc::ServerBuilder builder;
        int selected_port = 0;
        builder.AddListeningPort(address, grpc::InsecureServerCredentials(), &selected_port);
        builder.RegisterService(&service);
        std::unique_ptr<grpc::Server> server = builder.BuildAndStart();
        if (!server || selected_port == 0) {
            std::cerr << "Cannot start coordinator on " << address << '\n';
            return 1;
        }
        std::cout << "Coordinator listening on 127.0.0.1:" << selected_port << std::endl;
        server->Wait();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "Error: " << error.what() << '\n';
        return 1;
    }
}
