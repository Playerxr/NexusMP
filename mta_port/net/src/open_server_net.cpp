/*****************************************************************************
 *  mta_port — Implémentation open-source GPLv3 de CNetServer
 *  Transport UDP POSIX/Android avec framing MTA ouvert.
 *****************************************************************************/
#include "mta_port/open_server_net.hpp"
#include "mta_port/open_bitstream.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstring>
#include <random>
#include <vector>

namespace mta_port::net {

namespace {

constexpr uint8_t kOpenMtaMagic0 = 'M';
constexpr uint8_t kOpenMtaMagic1 = 'A';
constexpr std::size_t kFrameHeaderBytes = 7u;

}  // namespace

OpenMtaServerNet::OpenMtaServerNet() {
    std::memset(&m_stats, 0, sizeof(m_stats));
    m_packetStats.fill(SPacketStat{0, 0, 0});
}

OpenMtaServerNet::~OpenMtaServerNet() {
    StopNetwork();
}

bool OpenMtaServerNet::StartNetwork(const char* szIP, unsigned short usServerPort,
                                    unsigned int uiAllowedPlayers, const char* szServerName) {
    StopNetwork();
    const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return false;
    }

    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }

    int reuse = 1;
    ::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(usServerPort);
    if (szIP && szIP[0] != '\0') {
        if (::inet_pton(AF_INET, szIP, &addr.sin_addr) != 1) {
            ::close(fd);
            return false;
        }
    } else {
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
    }

    if (::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        ::close(fd);
        return false;
    }

    sockaddr_in bound{};
    socklen_t boundLen = sizeof(bound);
    if (::getsockname(fd, reinterpret_cast<sockaddr*>(&bound), &boundLen) == 0) {
        m_boundPort = ntohs(bound.sin_port);
    } else {
        m_boundPort = usServerPort;
    }

    m_socket = fd;
    m_maxConnections = static_cast<unsigned short>(uiAllowedPlayers);
    m_serverName = szServerName ? szServerName : "MTA OpenNet Server";
    return true;
}

void OpenMtaServerNet::StopNetwork() {
    if (m_socket >= 0) {
        ::close(m_socket);
        m_socket = -1;
    }
    m_boundPort = 0;
    m_clientVersions.clear();
}

void OpenMtaServerNet::DoPulse() {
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

        const NetServerPlayerID peer(
            static_cast<unsigned long>(from.sin_addr.s_addr),
            ntohs(from.sin_port));
        m_clientVersions[peer] = bsVer;

        m_stats.bytesReceived += static_cast<unsigned long long>(n);
        m_stats.packetsReceived += 1;
        m_packetStats[pktId].iCount += 1;
        m_packetStats[pktId].iTotalBytes += static_cast<int>(payloadLen);

        if (m_packetHandler) {
            OpenNetBitStream bs(buf + kFrameHeaderBytes, payloadLen, bsVer);
            auto* extra = new SNetExtraInfo();
            extra->m_bHasPing = true;
            extra->m_uiPing = 1;
            m_packetHandler(pktId, peer, &bs, extra);
            extra->Release();
        }
    }
}

void OpenMtaServerNet::RegisterPacketHandler(PPACKETHANDLER pfnPacketHandler) {
    m_packetHandler = pfnPacketHandler;
}

bool OpenMtaServerNet::GetNetworkStatistics(NetStatistics* pDest, const NetServerPlayerID&) {
    if (!pDest) return false;
    *pDest = m_stats;
    return true;
}

const SPacketStat* OpenMtaServerNet::GetPacketStats() {
    return m_packetStats.data();
}

bool OpenMtaServerNet::GetBandwidthStatistics(SBandwidthStatistics* pDest) {
    if (!pDest) return false;
    *pDest = SBandwidthStatistics{};
    pDest->llOutgoingUDPByteCount = static_cast<long long>(m_stats.bytesSent);
    pDest->llIncomingUDPByteCount = static_cast<long long>(m_stats.bytesReceived);
    pDest->llOutgoingUDPPacketCount = static_cast<long long>(m_stats.packetsSent);
    pDest->llIncomingUDPPacketCount = static_cast<long long>(m_stats.packetsReceived);
    return true;
}

bool OpenMtaServerNet::GetNetPerformanceStatistics(SNetPerformanceStatistics* pDest, bool) {
    if (!pDest) return false;
    std::memset(pDest, 0, sizeof(*pDest));
    return true;
}

void OpenMtaServerNet::GetPingStatus(SFixedString<32>* pstrStatus) {
    if (pstrStatus) *pstrStatus = "open-mta-udp";
}

bool OpenMtaServerNet::GetSyncThreadStatistics(SSyncThreadStatistics* pDest, bool) {
    if (!pDest) return false;
    std::memset(pDest, 0, sizeof(*pDest));
    return true;
}

NetBitStreamInterface* OpenMtaServerNet::AllocateNetServerBitStream(
    unsigned short usBitStreamVersion, const void* pData, uint uiDataSize, bool /*bCopyData*/) {
    return new OpenNetBitStream(pData, uiDataSize, usBitStreamVersion);
}

void OpenMtaServerNet::DeallocateNetServerBitStream(NetBitStreamInterface* bitStream) {
    if (bitStream) {
        bitStream->Release();
    }
}

bool OpenMtaServerNet::sendFrameToPeer(const NetServerPlayerID& peer, const uint8_t* data, std::size_t len) {
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_addr.s_addr = static_cast<in_addr_t>(peer.GetBinaryAddress());
    dst.sin_port = htons(peer.GetPort());
    const ssize_t sent = ::sendto(
        m_socket, data, len, 0,
        reinterpret_cast<const sockaddr*>(&dst), sizeof(dst));
    if (sent < 0) return false;
    m_stats.bytesSent += static_cast<unsigned long long>(sent);
    m_stats.packetsSent += 1;
    return true;
}

bool OpenMtaServerNet::SendPacket(unsigned char ucPacketID, const NetServerPlayerID& playerID,
                                  NetBitStreamInterface* bitStream, bool bBroadcast,
                                  NetServerPacketPriority, NetServerPacketReliability, ePacketOrdering) {
    if (m_socket < 0 || !bitStream) {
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

    if (bBroadcast) {
        bool anyOk = false;
        for (const auto& entry : m_clientVersions) {
            if (entry.first != playerID) {
                anyOk = sendFrameToPeer(entry.first, frame.data(), frame.size()) || anyOk;
            }
        }
        return anyOk;
    }
    return sendFrameToPeer(playerID, frame.data(), frame.size());
}

void OpenMtaServerNet::GetPlayerIP(const NetServerPlayerID& playerID, char strIP[22], unsigned short* usPort) {
    in_addr addr{};
    addr.s_addr = static_cast<in_addr_t>(playerID.GetBinaryAddress());
    if (strIP) {
        ::inet_ntop(AF_INET, &addr, strIP, 22);
    }
    if (usPort) {
        *usPort = playerID.GetPort();
    }
}

void OpenMtaServerNet::Kick(const NetServerPlayerID& PlayerID) {
    m_clientVersions.erase(PlayerID);
}

void OpenMtaServerNet::SetPassword(const char* szPassword) {
    m_password = szPassword ? szPassword : "";
}

void OpenMtaServerNet::SetMaximumIncomingConnections(unsigned short numberAllowed) {
    m_maxConnections = numberAllowed;
}

CNetHTTPDownloadManagerInterface* OpenMtaServerNet::GetHTTPDownloadManager(EDownloadModeType) {
    return nullptr;
}

void OpenMtaServerNet::SetClientBitStreamVersion(const NetServerPlayerID& PlayerID, unsigned short usBitStreamVersion) {
    m_clientVersions[PlayerID] = usBitStreamVersion;
}

void OpenMtaServerNet::ClearClientBitStreamVersion(const NetServerPlayerID& PlayerID) {
    m_clientVersions.erase(PlayerID);
}

void OpenMtaServerNet::SetChecks(const char*, const char*, const char*, int, bool, const char*) {}
unsigned int OpenMtaServerNet::GetPendingPacketCount() { return 0; }
void OpenMtaServerNet::GetNetRoute(SFixedString<32>* pstrRoute) {
    if (pstrRoute) *pstrRoute = "open-udp";
}
bool OpenMtaServerNet::InitServerId(const char*) { return true; }
void OpenMtaServerNet::ResendModPackets(const NetServerPlayerID&) {}
void OpenMtaServerNet::ResendACPackets(const NetServerPlayerID&) {}
void OpenMtaServerNet::GetClientSerialAndVersion(const NetServerPlayerID&,
                                                 SFixedString<32>& strSerial,
                                                 SFixedString<64>& strExtra,
                                                 SFixedString<32>& strVersion) {
    strSerial = "OPEN-MTA-ANDROID";
    strExtra = "mta_port_open_net";
    strVersion = "1.7.0-android-port";
}
void OpenMtaServerNet::SetNetOptions(const SNetOptions&) {}

void OpenMtaServerNet::GenerateRandomData(void* pOutData, uint uiLength) {
    if (!pOutData || uiLength == 0) return;
    std::random_device rd;
    auto* bytes = static_cast<uint8_t*>(pOutData);
    for (uint i = 0; i < uiLength; ++i) {
        bytes[i] = static_cast<uint8_t>(rd() & 0xFFu);
    }
}

void OpenMtaServerNet::SetMinClientRequirement(const char* szVersion) {
    m_minClientVer = szVersion ? szVersion : "";
}

}  // namespace mta_port::net
