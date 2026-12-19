/*****************************************************************************
 *  mta_port — Implémentation open-source GPLv3 de CNet (Client/sdk/net/CNet.h)
 *  Transport UDP POSIX/Android avec framing MTA ouvert.
 *****************************************************************************/
#include "mta_port/open_client_net.hpp"
#include "mta_port/open_bitstream.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace mta_port::net {

namespace {

constexpr uint8_t kOpenMtaMagic0 = 'M';
constexpr uint8_t kOpenMtaMagic1 = 'A';
constexpr std::size_t kFrameHeaderBytes = 7u;  // [magic:2][pktId:1][bsVer:2][len:2]

}  // namespace

OpenMtaClientNet::OpenMtaClientNet() {
    std::memset(&m_stats, 0, sizeof(m_stats));
    m_packetStats.fill(SPacketStat{0, 0, 0});
}

OpenMtaClientNet::~OpenMtaClientNet() {
    StopNetwork();
}

bool OpenMtaClientNet::StartNetwork(const char* szServerHost, unsigned short usServerPort, bool /*bPacketTag*/) {
    StopNetwork();
    if (!szServerHost || usServerPort == 0) {
        return false;
    }

    in_addr resolved{};
    if (::inet_pton(AF_INET, szServerHost, &resolved) != 1) {
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo* res = nullptr;
        if (::getaddrinfo(szServerHost, nullptr, &hints, &res) != 0 || !res) {
            return false;
        }
        resolved = reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr;
        ::freeaddrinfo(res);
    }

    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return false;
    }

    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }

    sockaddr_in localAddr{};
    localAddr.sin_family = AF_INET;
    localAddr.sin_addr.s_addr = htonl(INADDR_ANY);
    localAddr.sin_port = htons(m_clientPort);
    if (::bind(fd, reinterpret_cast<sockaddr*>(&localAddr), sizeof(localAddr)) != 0) {
        ::close(fd);
        return false;
    }

    m_socket = fd;
    m_serverHost = szServerHost;
    m_serverPort = usServerPort;
    m_serverHostPort = m_serverHost + ":" + std::to_string(usServerPort);
    m_serverAddrV4 = resolved.s_addr;
    m_connected = true;
    return true;
}

void OpenMtaClientNet::StopNetwork() {
    if (m_socket >= 0) {
        ::close(m_socket);
        m_socket = -1;
    }
    m_connected = false;
}

void OpenMtaClientNet::SetFakeLag(unsigned short, unsigned short, unsigned short, int) {}

bool OpenMtaClientNet::IsReady() {
    return m_socket >= 0;
}

bool OpenMtaClientNet::IsConnected() {
    return m_connected && m_socket >= 0;
}

void OpenMtaClientNet::DoPulse() {
    if (m_socket < 0) {
        return;
    }
    uint8_t buf[65536];
    for (int i = 0; i < 64; ++i) {
        sockaddr_in from{};
        socklen_t fromLen = sizeof(from);
        const ssize_t n = ::recvfrom(
            m_socket, buf, sizeof(buf), 0,
            reinterpret_cast<sockaddr*>(&from), &fromLen);
        if (n <= 0) {
            break;
        }
        if (static_cast<std::size_t>(n) < kFrameHeaderBytes) {
            continue;
        }
        if (buf[0] != kOpenMtaMagic0 || buf[1] != kOpenMtaMagic1) {
            continue;
        }
        const unsigned char pktId = buf[2];
        const unsigned short bsVer =
            static_cast<unsigned short>((static_cast<uint16_t>(buf[3]) << 8u) | buf[4]);
        const uint16_t payloadLen =
            static_cast<uint16_t>((static_cast<uint16_t>(buf[5]) << 8u) | buf[6]);
        if (kFrameHeaderBytes + payloadLen > static_cast<std::size_t>(n)) {
            continue;
        }

        m_stats.bytesReceived += static_cast<unsigned long long>(n);
        m_stats.packetsReceived += 1;
        m_packetStats[pktId].iCount += 1;
        m_packetStats[pktId].iTotalBytes += static_cast<int>(payloadLen);

        if (m_packetHandler) {
            auto* bs = new OpenNetBitStream(buf + kFrameHeaderBytes, payloadLen, bsVer);
            m_packetHandler(pktId, *bs);
            bs->Release();
        }
    }
}

void OpenMtaClientNet::Shutdown() {
    StopNetwork();
}

void OpenMtaClientNet::RegisterPacketHandler(PPACKETHANDLER pfnPacketHandler) {
    m_packetHandler = pfnPacketHandler;
}

NetBitStreamInterface* OpenMtaClientNet::AllocateNetBitStream() {
    return new OpenNetBitStream(m_serverBitStreamVersion);
}

void OpenMtaClientNet::DeallocateNetBitStream(NetBitStreamInterface* bitStream) {
    if (bitStream) {
        bitStream->Release();
    }
}

bool OpenMtaClientNet::SendPacket(unsigned char ucPacketID, NetBitStreamInterface* bitStream,
                                  NetPacketPriority /*packetPriority*/,
                                  NetPacketReliability /*packetReliability*/,
                                  ePacketOrdering /*packetOrdering*/) {
    if (m_socket < 0 || !m_connected || !bitStream) {
        return false;
    }
    const int payloadLen = bitStream->GetNumberOfBytesUsed();
    if (payloadLen < 0 || payloadLen > 60000) {
        return false;
    }
    std::vector<uint8_t> frame(kFrameHeaderBytes + static_cast<std::size_t>(payloadLen));
    frame[0] = kOpenMtaMagic0;
    frame[1] = kOpenMtaMagic1;
    frame[2] = ucPacketID;
    const unsigned short ver = bitStream->Version();
    frame[3] = static_cast<uint8_t>((ver >> 8u) & 0xFFu);
    frame[4] = static_cast<uint8_t>(ver & 0xFFu);
    frame[5] = static_cast<uint8_t>((static_cast<uint16_t>(payloadLen) >> 8u) & 0xFFu);
    frame[6] = static_cast<uint8_t>(static_cast<uint16_t>(payloadLen) & 0xFFu);
    if (payloadLen > 0 && bitStream->GetData()) {
        std::memcpy(frame.data() + kFrameHeaderBytes, bitStream->GetData(), static_cast<std::size_t>(payloadLen));
    }

    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_addr.s_addr = m_serverAddrV4;
    dst.sin_port = htons(m_serverPort);
    const ssize_t sent = ::sendto(
        m_socket, frame.data(), frame.size(), 0,
        reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
    if (sent < 0) {
        return false;
    }
    m_stats.bytesSent += static_cast<unsigned long long>(sent);
    m_stats.packetsSent += 1;
    return true;
}

void OpenMtaClientNet::SetClientPort(unsigned short usClientPort) {
    m_clientPort = usClientPort;
}

const char* OpenMtaClientNet::GetConnectedServer(bool bIncludePort) {
    return bIncludePort ? m_serverHostPort.c_str() : m_serverHost.c_str();
}

bool OpenMtaClientNet::GetNetworkStatistics(NetStatistics* pDest) {
    if (!pDest) return false;
    *pDest = m_stats;
    return true;
}

const SPacketStat* OpenMtaClientNet::GetPacketStats() {
    return m_packetStats.data();
}

int OpenMtaClientNet::GetPing() {
    return 1;
}

unsigned long OpenMtaClientNet::GetTime() {
    return SharedUtil::GetTickCount32();
}

const char* OpenMtaClientNet::GetLocalIP() {
    return m_localIp.c_str();
}

void OpenMtaClientNet::GetSerial(char* szSerial, size_t maxLength) {
    if (!szSerial || maxLength == 0) return;
    std::strncpy(szSerial, m_serial.c_str(), maxLength - 1);
    szSerial[maxLength - 1] = '\0';
}

unsigned char OpenMtaClientNet::GetConnectionError() {
    return m_connectionError;
}

void OpenMtaClientNet::SetConnectionError(unsigned char ucConnectionError) {
    m_connectionError = ucConnectionError;
}

void OpenMtaClientNet::Reset() {
    StopNetwork();
    std::memset(&m_stats, 0, sizeof(m_stats));
}

CNetHTTPDownloadManagerInterface* OpenMtaClientNet::GetHTTPDownloadManager(EDownloadModeType) {
    return &m_httpManager;
}

void OpenMtaClientNet::SetServerBitStreamVersion(unsigned short usServerBitStreamVersion) {
    m_serverBitStreamVersion = usServerBitStreamVersion;
}

unsigned short OpenMtaClientNet::GetServerBitStreamVersion() {
    return m_serverBitStreamVersion;
}

void OpenMtaClientNet::GetStatus(char* szStatus, size_t maxLength) {
    if (!szStatus || maxLength == 0) return;
    const char* s = m_connected ? "open-mta-udp:connected" : "open-mta-udp:idle";
    std::strncpy(szStatus, s, maxLength - 1);
    szStatus[maxLength - 1] = '\0';
}

unsigned short OpenMtaClientNet::GetNetRev() { return 1; }
unsigned short OpenMtaClientNet::GetNetRel() { return 1; }
const char* OpenMtaClientNet::GetNextBuffer() { return ""; }
const char* OpenMtaClientNet::GetDiagnosticStatus() { return "mta_port::OpenMtaClientNet (GPLv3)"; }
void OpenMtaClientNet::UpdatePingStatus(const char*, size_t, ushort&, bool& isVerified) { isVerified = false; }
bool OpenMtaClientNet::VerifySignature(const char*, unsigned long) { return false; }
void OpenMtaClientNet::ResetStub(DWORD, ...) {}
void OpenMtaClientNet::ResetStub(DWORD, va_list) {}
const char* OpenMtaClientNet::GetCurrentServerId(bool) { return "open-mta-server"; }
bool OpenMtaClientNet::CheckFile(const char*, const char*, const void*, size_t) { return true; }
uint OpenMtaClientNet::GetExtendedErrorCode() { return 0; }
void OpenMtaClientNet::SetTimeoutTime(uint uiTimeoutTime) { m_timeoutMs = uiTimeoutTime; }
bool OpenMtaClientNet::ValidateBinaryFileName(const char* szFilename) { return szFilename != nullptr && szFilename[0] != '\0'; }
CBinaryFileInterface* OpenMtaClientNet::AllocateBinaryFile() { return nullptr; }
bool OpenMtaClientNet::EncryptDumpfile(const char*, const char*) { return false; }
bool OpenMtaClientNet::DeobfuscateScript(const char*, uint, const char**, uint*, const char*) { return false; }
void OpenMtaClientNet::PostCrash() {}

int OpenMtaClientNet::SendTo(SOCKET s, const char* buf, int len, int flags,
                             const struct sockaddr* to, int tolen) {
    return static_cast<int>(::sendto(s, buf, static_cast<size_t>(len), flags, to, static_cast<socklen_t>(tolen)));
}

}  // namespace mta_port::net
