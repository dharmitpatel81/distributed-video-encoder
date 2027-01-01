#include "port.h"
#include "job_service.h"

#include <grpcpp/grpcpp.h>
#include <iostream>
#include <memory>
#include <string_view>

int main(int argc, char* argv[]) {
    if (argc == 2 && std::string_view{argv[1]} == "--help") {
        std::cout << "Usage: video-coordinator [--port 0..65535]\n"
                  << "Local Ping and job registry; default 127.0.0.1:50051. Stop with Ctrl+C.\n";
        return 0;
    }
    try {
        if (argc != 1 && (argc != 3 || std::string_view(argv[1]) != "--port"))
            throw std::invalid_argument("Expected optional --port <number>");
        const auto address = argc == 1 ? encoding::rpc::endpoint()
                                       : encoding::rpc::endpoint(argv[2], true);
        encoding::rpc::JobService service;  // Must outlive the server that references it.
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
