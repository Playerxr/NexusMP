#pragma once

#include "nexus/core/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace nexus::net {

struct UdpEndpoint {
    std::string host{"127.0.0.1"};
    std::uint16_t port{0};

    std::string toKey() const {
        return host + ":" + std::to_string(port);
    }

    bool operator==(const UdpEndpoint& rhs) const noexcept {
        return port == rhs.port && host == rhs.host;
    }
};

struct UdpDatagram {
    UdpEndpoint sender{};
    std::vector<std::uint8_t> payload{};
};

/**
 * Cross-platform non-blocking UDP Socket transport (WinSock2 on Windows, BSD/POSIX on Linux & Android NDK).
 */
class UdpTransport {
public:
    UdpTransport();
    ~UdpTransport();

    UdpTransport(const UdpTransport&) = delete;
    UdpTransport& operator=(const UdpTransport&) = delete;

    core::Status bindAny(std::uint16_t port = 0);
    void close() noexcept;

    bool isOpen() const noexcept;
    std::uint16_t localPort() const noexcept { return localPort_; }

    bool sendTo(const UdpEndpoint& dest, const std::vector<std::uint8_t>& bytes);
    bool pollReceive(UdpDatagram& outDatagram);

private:
    std::intptr_t socketHandle_{-1};
    std::uint16_t localPort_{0};
};

} // namespace nexus::net
