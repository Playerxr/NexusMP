/*****************************************************************************
 *  mta_port — Implémentation open-source GPLv3 de CNetServer
 *  Conforme à upstream/mtasa-blue/Server/sdk/net/CNetServer.h
 *  Utilisable en bibliothèque statique (tests) ET en module drop-in net.so
 *  chargé directement par le serveur officiel mta-server64 (core.so/deathmatch.so).
 *****************************************************************************/
#pragma once

#include <SharedUtil.h>
#include <net/CNetServer.h>

#include "mta_port/open_http_manager.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>

namespace mta_port::net {

class OpenMtaServerNet final : public CNetServer {
public:
    OpenMtaServerNet();
    ~OpenMtaServerNet();

    unsigned short GetBoundPort() const;

    // CNetServer interface (upstream/mtasa-blue/Server/sdk/net/CNetServer.h)
    bool StartNetwork(const char* szIP, unsigned short usServerPort,
                      unsigned int uiAllowedPlayers, const char* szServerName) override;
    void StopNetwork() override;
    void DoPulse() override;
    void RegisterPacketHandler(PPACKETHANDLER pfnPacketHandler) override;

    bool GetNetworkStatistics(NetStatistics* pDest, const NetServerPlayerID& PlayerID) override;
    const SPacketStat* GetPacketStats() override;
    bool GetBandwidthStatistics(SBandwidthStatistics* pDest) override;
    bool GetNetPerformanceStatistics(SNetPerformanceStatistics* pDest, bool bResetCounters) override;
    void GetPingStatus(SFixedString<32>* pstrStatus) override;
    bool GetSyncThreadStatistics(SSyncThreadStatistics* pDest, bool bResetCounters) override;

    NetBitStreamInterface* AllocateNetServerBitStream(
        unsigned short usBitStreamVersion, const void* pData = nullptr,
        uint uiDataSize = 0, bool bCopyData = false) override;
    void DeallocateNetServerBitStream(NetBitStreamInterface* bitStream) override;
    bool SendPacket(unsigned char ucPacketID, const NetServerPlayerID& playerID,
                    NetBitStreamInterface* bitStream, bool bBroadcast,
                    NetServerPacketPriority packetPriority,
                    NetServerPacketReliability packetReliability,
                    ePacketOrdering packetOrdering = PACKET_ORDERING_DEFAULT) override;

    void GetPlayerIP(const NetServerPlayerID& playerID, char strIP[22], unsigned short* usPort) override;
    void Kick(const NetServerPlayerID& PlayerID) override;
    void SetPassword(const char* szPassword) override;
    void SetMaximumIncomingConnections(unsigned short numberAllowed) override;
    CNetHTTPDownloadManagerInterface* GetHTTPDownloadManager(EDownloadModeType iMode) override;
    void SetClientBitStreamVersion(const NetServerPlayerID& PlayerID, unsigned short usBitStreamVersion) override;
    void ClearClientBitStreamVersion(const NetServerPlayerID& PlayerID) override;
    void SetChecks(const char* szDisableComboACMap, const char* szDisableACMap,
                   const char* szEnableSDMap, int iEnableClientChecks,
                   bool bHideAC, const char* szImgMods) override;
    unsigned int GetPendingPacketCount() override;
    void GetNetRoute(SFixedString<32>* pstrRoute) override;
    bool InitServerId(const char* szPath) override;
    void ResendModPackets(const NetServerPlayerID& playerID) override;
    void ResendACPackets(const NetServerPlayerID& playerID) override;
    void GetClientSerialAndVersion(const NetServerPlayerID& playerID,
                                   SFixedString<32>& strSerial,
                                   SFixedString<64>& strExtra,
                                   SFixedString<32>& strVersion) override;
    void SetNetOptions(const SNetOptions& options) override;
    void GenerateRandomData(void* pOutData, uint uiLength) override;
    bool ValidateHttpCacheFileName(const char* szFilename) override;
    bool DeobfuscateScript(const char* cpInBuffer, uint uiInSize,
                           const char** pcpOutBuffer, uint* puiOutSize,
                           const char* szScriptName) override;
    bool IsValidSocket(const NetServerPlayerID& playerID) override;
    void SetMinClientRequirement(const char* szVersion) override;

private:
    bool sendFrameToPeerLocked(int fd, const NetServerPlayerID& peer, const uint8_t* data, std::size_t len);

    mutable std::mutex m_mutex;
    int m_socket{-1};
    unsigned short m_boundPort{0};
    unsigned short m_maxConnections{64};
    std::string m_serverName;
    std::string m_password;
    std::string m_minClientVer;
    PPACKETHANDLER m_packetHandler{nullptr};
    std::map<NetServerPlayerID, unsigned short> m_clientVersions;
    NetStatistics m_stats{};
    std::array<SPacketStat, 256> m_packetStats{};
    OpenHttpDownloadManager m_httpManager;
};

}  // namespace mta_port::net
