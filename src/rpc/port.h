#pragma once

#include <charconv>
#include <stdexcept>
#include <string>
#include <string_view>

namespace encoding::rpc {
// Keep this first RPC demo on loopback. Port 0 lets server tests request a free
// port from the OS without guessing which fixed port is available.
inline std::string endpoint(int argc, char* argv[], int first_option, bool server) {
    int port = 50051;
    if (argc != first_option) {
        if (argc != first_option + 2 || std::string_view{argv[first_option]} != "--port") {
            throw std::invalid_argument("Expected optional --port <number>");
        }
        const std::string_view value{argv[first_option + 1]};
        const auto result = std::from_chars(value.data(), value.data() + value.size(), port);
        if (result.ec != std::errc{} || result.ptr != value.data() + value.size() ||
            port < (server ? 0 : 1) || port > 65535) {
            throw std::invalid_argument(server ? "Port must be between 0 and 65535"
                                               : "Port must be between 1 and 65535");
        }
    }
    return "127.0.0.1:" + std::to_string(port);
}
}  // namespace encoding::rpc
