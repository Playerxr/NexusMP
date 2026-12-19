/*****************************************************************************
 *  mta_port — Implémentation open-source GPLv3 de CNet (Client/sdk/net/CNet.h)
 *  Remplace le module binaire fermé netc.dll pour Linux & Android ARM64.
 *****************************************************************************/
#pragma once

#include <SharedUtil.h>

#ifndef _WIN32
#include <sys/socket.h>
using SOCKET = int;
#else
#include <winsock2.h>
#endif

#include <net/CNet.h>

#include "mta_port/open_http_manager.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

namespace mta_port::net {

class OpenMtaClientNet final : public CNet {
public:
    OpenMtaClientNet();
    ~OpenMtaClientNet();

    // CNet interface (upstream/mtasa-blue/Client/sdk/net/CNet.h)
    bool StartNetwork(const char* szServerHost, unsigned short usServerPort, bool bPacketTag = false) override;
    void StopNetwork() override;
    void SetFakeLag(unsigned short usPacketLoss, unsigned short usMinExtraPing,
                    unsigned short usExtraPingVariance, int iKBPSLimit) override;
    bool IsReady() override;
    bool IsConnected() override;
    void DoPulse() override;
    void Shutdown() override;
    void RegisterPacketHandler(PPACKETHANDLER pfnPacketHandler) override;

    NetBitStreamInterface* AllocateNetBitStream() override;
    void DeallocateNetBitStream(NetBitStreamInterface* bitStream) override;
    bool SendPacket(unsigned char ucPacketID, NetBitStreamInterface* bitStream,
                    NetPacketPriority packetPriority, NetPacketReliability packetReliability,
                    ePacketOrdering packetOrdering = PACKET_ORDERING_DEFAULT) override;

    void SetClientPort(unsigned short usClientPort) override;
    const char* GetConnectedServer(bool bIncludePort = false) override;
    bool GetNetworkStatistics(NetStatistics* pDest) override;
    const SPacketStat* GetPacketStats() override;
    int GetPing() override;
    unsigned long GetTime() override;
    const char* GetLocalIP() override;
    void GetSerial(char* szSerial, size_t maxLength) override;
    unsigned char GetConnectionError() override;
    void SetConnectionError(unsigned char ucConnectionError) override;
    void Reset() override;
    CNetHTTPDownloadManagerInterface* GetHTTPDownloadManager(EDownloadModeType iMode) override;
    void SetServerBitStreamVersion(unsigned short usServerBitStreamVersion) override;
    unsigned short GetServerBitStreamVersion() override;
    void GetStatus(char* szStatus, size_t maxLength) override;
    unsigned short GetNetRev() override;
    unsigned short GetNetRel() override;
    const char* GetNextBuffer() override;
    const char* GetDiagnosticStatus() override;
    void UpdatePingStatus(const char* status, size_t statusLength, ushort& usDataRef, bool& isVerified) override;
    bool VerifySignature(const char* pData, unsigned long ulSize) override;
    void ResetStub(DWORD dwType, ...) override;
    void ResetStub(DWORD dwType, va_list) override;
    const char* GetCurrentServerId(bool bPreviousVer) override;
    bool CheckFile(const char* szType, const char* szFilename,
                   const void* pData = nullptr, size_t sizeData = 0) override;
    uint GetExtendedErrorCode() override;
    void SetTimeoutTime(uint uiTimeoutTime) override;
    bool ValidateBinaryFileName(const char* szFilename) override;
    CBinaryFileInterface* AllocateBinaryFile() override;
    bool EncryptDumpfile(const char* szClearPathFilename, const char* szEncryptedPathFilename) override;
    bool DeobfuscateScript(const char* cpInBuffer, uint uiInSize,
                           const char** pcpOutBuffer, uint* puiOutSize,
                           const char* szScriptName) override;
    void PostCrash() override;
    int SendTo(SOCKET s, const char* buf, int len, int flags,
               const struct sockaddr* to, int tolen) override;

private:
    int m_socket{-1};
    bool m_connected{false};
    unsigned short m_clientPort{0};
    unsigned short m_serverPort{0};
    unsigned short m_serverBitStreamVersion{static_cast<unsigned short>(eBitStreamVersion::Latest)};
    unsigned char m_connectionError{0};
    uint m_timeoutMs{10000};
    std::string m_serverHost;
    std::string m_serverHostPort;
    std::string m_localIp{"127.0.0.1"};
    std::string m_serial{"A1B2C3D4E5F60718293A4B5C6D7E8F90"};
    PPACKETHANDLER m_packetHandler{nullptr};
    NetStatistics m_stats{};
    std::array<SPacketStat, 256> m_packetStats{};
    uint32_t m_serverAddrV4{0};
    OpenHttpDownloadManager m_httpManager;
};

}  // namespace mta_port::net
