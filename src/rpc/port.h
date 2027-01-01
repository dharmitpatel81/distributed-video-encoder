#pragma once

#include <charconv>
#include <stdexcept>
#include <string>
#include <string_view>

namespace encoding::rpc {
// Keep this first RPC demo on loopback. Port 0 lets server tests request a free
// port from the OS without guessing which fixed port is available.
inline std::string endpoint(std::string_view value = "50051", bool server = false) {
    int port = 0;
    const auto end = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, port);
    if (result.ec != std::errc{} || result.ptr != end ||
        port < (server ? 0 : 1) || port > 65535) {
        throw std::invalid_argument(server ? "Port must be between 0 and 65535"
                                           : "Port must be between 1 and 65535");
    }
    return "127.0.0.1:" + std::to_string(port);
}
}  // namespace encoding::rpc
