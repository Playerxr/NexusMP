#include "nexus/net/udp_transport.hpp"

#include <cstring>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace nexus::net {

namespace {
#if defined(_WIN32)
struct WinsockInitializer {
    WinsockInitializer() {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
    }
    ~WinsockInitializer() {
        WSACleanup();
    }
};

void ensureNetworkInit() {
    static WinsockInitializer init{};
    (void)init;
}
#else
void ensureNetworkInit() {}
#endif
} // namespace

UdpTransport::UdpTransport() {
    ensureNetworkInit();
}

UdpTransport::~UdpTransport() {
    close();
}

bool UdpTransport::isOpen() const noexcept {
    return socketHandle_ != -1;
}

void UdpTransport::close() noexcept {
    if (socketHandle_ != -1) {
#if defined(_WIN32)
        closesocket(static_cast<SOCKET>(socketHandle_));
#else
        ::close(static_cast<int>(socketHandle_));
#endif
        socketHandle_ = -1;
        localPort_ = 0;
    }
}

core::Status UdpTransport::bindAny(std::uint16_t port) {
    close();

#if defined(_WIN32)
    SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        return core::Status::failure("Failed to create UDP socket");
    }
    u_long nonBlocking = 1;
    if (ioctlsocket(s, FIONBIO, &nonBlocking) != 0) {
        closesocket(s);
        return core::Status::failure("Failed to set non-blocking mode on WinSock UDP socket");
    }
#else
    int s = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) {
        return core::Status::failure("Failed to create POSIX UDP socket");
    }
    const int flags = fcntl(s, F_GETFL, 0);
    if (flags < 0 || fcntl(s, F_SETFL, flags | O_NONBLOCK) < 0) {
        ::close(s);
        return core::Status::failure("Failed to set O_NONBLOCK on POSIX UDP socket");
    }
#endif

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);

    if (::bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
#if defined(_WIN32)
        closesocket(s);
#else
        ::close(s);
#endif
        return core::Status::failure("Failed to bind UDP port " + std::to_string(port));
    }

    sockaddr_in bound{};
#if defined(_WIN32)
    int boundLen = sizeof(bound);
#else
    socklen_t boundLen = sizeof(bound);
#endif
    if (::getsockname(s, reinterpret_cast<sockaddr*>(&bound), &boundLen) == 0) {
        localPort_ = ntohs(bound.sin_port);
    } else {
        localPort_ = port;
    }

    socketHandle_ = static_cast<std::intptr_t>(s);
    return core::Status::success();
}

bool UdpTransport::sendTo(const UdpEndpoint& dest, const std::vector<std::uint8_t>& bytes) {
    if (!isOpen() || bytes.empty()) return false;

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(dest.port);
    if (::inet_pton(AF_INET, dest.host.c_str(), &addr.sin_addr) != 1) {
        return false;
    }

#if defined(_WIN32)
    const int sent = ::sendto(
        static_cast<SOCKET>(socketHandle_),
        reinterpret_cast<const char*>(bytes.data()),
        static_cast<int>(bytes.size()),
        0,
        reinterpret_cast<const sockaddr*>(&addr),
        sizeof(addr));
    return sent == static_cast<int>(bytes.size());
#else
    const ssize_t sent = ::sendto(
        static_cast<int>(socketHandle_),
        bytes.data(),
        bytes.size(),
        0,
        reinterpret_cast<const sockaddr*>(&addr),
        sizeof(addr));
    return sent == static_cast<ssize_t>(bytes.size());
#endif
}

bool UdpTransport::pollReceive(UdpDatagram& outDatagram) {
    if (!isOpen()) return false;

    std::uint8_t buffer[65507];
    sockaddr_in senderAddr{};
#if defined(_WIN32)
    int senderLen = sizeof(senderAddr);
    const int recvd = ::recvfrom(
        static_cast<SOCKET>(socketHandle_),
        reinterpret_cast<char*>(buffer),
        static_cast<int>(sizeof(buffer)),
        0,
        reinterpret_cast<sockaddr*>(&senderAddr),
        &senderLen);
    if (recvd <= 0) {
        return false;
    }
#else
    socklen_t senderLen = sizeof(senderAddr);
    const ssize_t recvd = ::recvfrom(
        static_cast<int>(socketHandle_),
        buffer,
        sizeof(buffer),
        0,
        reinterpret_cast<sockaddr*>(&senderAddr),
        &senderLen);
    if (recvd <= 0) {
        return false;
    }
#endif

    char ipStr[INET_ADDRSTRLEN]{};
    ::inet_ntop(AF_INET, &senderAddr.sin_addr, ipStr, sizeof(ipStr));
    outDatagram.sender.host = ipStr;
    outDatagram.sender.port = ntohs(senderAddr.sin_port);
    outDatagram.payload.assign(buffer, buffer + recvd);
    return true;
}

} // namespace nexus::net
