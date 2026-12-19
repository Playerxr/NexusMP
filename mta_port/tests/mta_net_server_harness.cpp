/*****************************************************************************
 *  mta_port — Harnais de test serveur CNetServer (TU séparé pour éviter toute
 *  collision de types globaux entre Client/sdk/net/CNet.h et Server/sdk/net/CNetServer.h)
 *  Contient :
 *   1) Harnais écho PACKET_ID_PLAYER_PURESYNC -> PACKET_ID_RETURN_SYNC
 *   2) Harnais protocole handshake MTA complet (miroir bit-à-bit de deathmatch.so)
 *****************************************************************************/
#include "mta_port/open_server_net.hpp"

#include <enums/HTTPDownloadType.h>
#include <net/Packets.h>
#include <version.h>

#include <cstring>
#include <memory>
#include <string>

namespace mta_port::tests {

struct ServerEchoState {
    mta_port::net::OpenMtaServerNet* server{nullptr};
    int packetsReceived{0};
    unsigned char lastPacketId{0};
    unsigned int lastElementId{0};
    float lastX{0.0f};
    float lastY{0.0f};
    float lastZ{0.0f};
};

static ServerEchoState gServerEchoState{};

static bool OnServerPacket(
    unsigned char ucPacketID,
    const NetServerPlayerID& socket,
    NetBitStreamInterface* bitStream,
    SNetExtraInfo* /*extraInfo*/) {
    gServerEchoState.packetsReceived += 1;
    gServerEchoState.lastPacketId = ucPacketID;
    if (bitStream) {
        ElementID elemId;
        float x = 0.0f, y = 0.0f, z = 0.0f;
        if (bitStream->Read(elemId) && bitStream->Read(x) && bitStream->Read(y) && bitStream->Read(z)) {
            gServerEchoState.lastElementId = elemId.Value();
            gServerEchoState.lastX = x;
            gServerEchoState.lastY = y;
            gServerEchoState.lastZ = z;

            if (gServerEchoState.server) {
                NetBitStreamInterface* reply =
                    gServerEchoState.server->AllocateNetServerBitStream(bitStream->Version());
                if (reply) {
                    reply->Write(elemId);
                    reply->Write(x);
                    reply->Write(y);
                    reply->Write(z);
                    gServerEchoState.server->SendPacket(
                        static_cast<unsigned char>(PACKET_ID_RETURN_SYNC),
                        socket,
                        reply,
                        false,
                        PACKET_PRIORITY_HIGH,
                        PACKET_RELIABILITY_RELIABLE_ORDERED);
                    gServerEchoState.server->DeallocateNetServerBitStream(reply);
                }
            }
        }
    }
    return true;
}

class OpenServerHarness {
public:
    OpenServerHarness() = default;
    ~OpenServerHarness() { stop(); }

    unsigned short startLoopback() {
        gServerEchoState = {};
        m_server = std::make_unique<mta_port::net::OpenMtaServerNet>();
        gServerEchoState.server = m_server.get();
        m_server->RegisterPacketHandler(&OnServerPacket);
        if (!m_server->StartNetwork("127.0.0.1", 0, 32, "MTA-OpenNet-Loopback")) {
            return 0;
        }
        return m_server->GetBoundPort();
    }

    void pulse() {
        if (m_server) m_server->DoPulse();
    }

    void stop() {
        if (m_server) {
            m_server->StopNetwork();
            m_server.reset();
        }
        gServerEchoState.server = nullptr;
    }

    int receivedCount() const { return gServerEchoState.packetsReceived; }
    unsigned char lastPacketId() const { return gServerEchoState.lastPacketId; }
    unsigned int lastElementId() const { return gServerEchoState.lastElementId; }

private:
    std::unique_ptr<mta_port::net::OpenMtaServerNet> m_server;
};

static std::unique_ptr<OpenServerHarness> gHarness;

unsigned short StartLoopbackMtaServer() {
    gHarness = std::make_unique<OpenServerHarness>();
    return gHarness->startLoopback();
}

void PulseLoopbackMtaServer() {
    if (gHarness) gHarness->pulse();
}

bool VerifyLoopbackMtaServerReceived(unsigned char expectedPktId, unsigned int expectedElemId) {
    if (!gHarness) return false;
    return gHarness->receivedCount() >= 1 &&
           gHarness->lastPacketId() == expectedPktId &&
           gHarness->lastElementId() == expectedElemId;
}

void StopLoopbackMtaServer() {
    gHarness.reset();
}

// ============================================================================
// Harnais 2 : Simulateur protocole handshake exact de deathmatch.so (pour ASan)
// ============================================================================
struct HandshakeServerState {
    mta_port::net::OpenMtaServerNet* server{nullptr};
    bool gotJoin{false};
    bool gotJoinData{false};
    bool gotInGameNotice{false};
    bool gotInitialDataStream{false};
    bool gotCommand{false};
    std::string clientNick;
    std::string lastCommand;
};

static HandshakeServerState gHsState{};
static std::unique_ptr<mta_port::net::OpenMtaServerNet> gHsServer;

static void sendChatEcho(const NetServerPlayerID& peer, ElementID srcId, const std::string& msg) {
    if (!gHsState.server) return;
    NetBitStreamInterface* bs = gHsState.server->AllocateNetServerBitStream(
        static_cast<unsigned short>(MTA_DM_BITSTREAM_VERSION));
    if (!bs) return;
    bs->Write(static_cast<unsigned char>(0));
    bs->Write(static_cast<unsigned char>(255));
    bs->Write(static_cast<unsigned char>(128));
    bs->WriteBit(false);
    bs->Write(srcId);
    bs->Write(static_cast<unsigned char>(0));
    bs->Write(msg.data(), static_cast<int>(msg.size()));
    gHsState.server->SendPacket(
        static_cast<unsigned char>(PACKET_ID_CHAT_ECHO),
        peer, bs, false, PACKET_PRIORITY_HIGH, PACKET_RELIABILITY_RELIABLE_ORDERED);
    gHsState.server->DeallocateNetServerBitStream(bs);
}

static bool OnHandshakePacket(
    unsigned char ucPacketID,
    const NetServerPlayerID& peer,
    NetBitStreamInterface* bs,
    SNetExtraInfo*) {
    if (!gHsState.server || !bs) return false;

    switch (static_cast<ePacketID>(ucPacketID)) {
        case PACKET_ID_PLAYER_JOIN: {
            gHsState.gotJoin = true;
            NetBitStreamInterface* reply = gHsState.server->AllocateNetServerBitStream(0);
            reply->Write(static_cast<unsigned short>(MTA_DM_BITSTREAM_VERSION));
            reply->WriteString(std::string_view("deathmatch"));
            gHsState.server->SendPacket(
                static_cast<unsigned char>(PACKET_ID_MOD_NAME),
                peer, reply, false, PACKET_PRIORITY_HIGH, PACKET_RELIABILITY_RELIABLE_ORDERED);
            gHsState.server->DeallocateNetServerBitStream(reply);
            return true;
        }
        case PACKET_ID_PLAYER_JOINDATA: {
            unsigned short netVer = 0, mtaVer = 0, bsVer = 0;
            std::string playerVer;
            bool optUpd = false;
            unsigned char gameVer = 0;
            std::string nick;
            char md5Buf[16];
            if (!bs->Read(netVer) || !bs->Read(mtaVer) || !bs->Read(bsVer) ||
                !bs->ReadString(playerVer) || !bs->ReadBit(optUpd) ||
                !bs->Read(gameVer) || !bs->ReadStringCharacters(nick, MAX_PLAYER_NICK_LENGTH) ||
                !bs->Read(md5Buf, 16)) {
                return false;
            }
            if (netVer != MTA_DM_NETCODE_VERSION) return false;
            while (!nick.empty() && nick.back() == '\0') nick.pop_back();
            gHsState.gotJoinData = true;
            gHsState.clientNick = nick;

            NetBitStreamInterface* reply = gHsState.server->AllocateNetServerBitStream(bsVer);
            reply->WriteString(std::string_view("MTA:SA Server 1.7 [GNU/Linux x64]"));
            reply->WriteString(std::string_view("1.7.0-1.00000.0"));
            gHsState.server->SendPacket(
                static_cast<unsigned char>(PACKET_ID_SERVER_JOIN_COMPLETE),
                peer, reply, false, PACKET_PRIORITY_HIGH, PACKET_RELIABILITY_RELIABLE_ORDERED);
            gHsState.server->DeallocateNetServerBitStream(reply);
            return true;
        }
        case PACKET_ID_RPC: {
            unsigned char rpcId = 255;
            if (!bs->Read(rpcId)) return false;
            if (rpcId == 0) {  // PLAYER_INGAME_NOTICE
                gHsState.gotInGameNotice = true;
                NetBitStreamInterface* reply = gHsState.server->AllocateNetServerBitStream(
                    static_cast<unsigned short>(MTA_DM_BITSTREAM_VERSION));
                reply->Write(ElementID(42u));   // Local PlayerID
                reply->Write(static_cast<uint8_t>(1));
                reply->Write(ElementID(1u));    // RootElementID
                reply->Write(static_cast<int>(0));
                reply->WriteBit(false);         // voice disabled
                unsigned char sampleRate = 1;
                unsigned char voiceQual = 4;
                reply->WriteBits(reinterpret_cast<const char*>(&sampleRate), 2);
                reply->WriteBits(reinterpret_cast<const char*>(&voiceQual), 4);
                reply->WriteCompressed(static_cast<unsigned int>(0));
                reply->WriteBit(false);         // fakelag
                reply->Write(static_cast<int>(4));
                reply->Write(static_cast<unsigned char>(HTTPDownloadType::HTTP_DOWNLOAD_DISABLED));
                reply->WriteString(std::string_view("Nexus-MTA Test Realm"));
                gHsState.server->SendPacket(
                    static_cast<unsigned char>(PACKET_ID_SERVER_JOINEDGAME),
                    peer, reply, false, PACKET_PRIORITY_HIGH, PACKET_RELIABILITY_RELIABLE_ORDERED);
                gHsState.server->DeallocateNetServerBitStream(reply);
                return true;
            } else if (rpcId == 1) {  // INITIAL_DATA_STREAM
                gHsState.gotInitialDataStream = true;
                // Envoie PACKET_ID_RESOURCE_START
                NetBitStreamInterface* resBs = gHsState.server->AllocateNetServerBitStream(
                    static_cast<unsigned short>(MTA_DM_BITSTREAM_VERSION));
                const std::string resName = "nexus_probe";
                resBs->Write(static_cast<unsigned char>(resName.size()));
                resBs->Write(resName.data(), static_cast<int>(resName.size()));
                resBs->Write(static_cast<unsigned int>(1));
                resBs->Write(static_cast<unsigned short>(7));
                resBs->Write(ElementID(100u));
                resBs->Write(ElementID(101u));
                resBs->Write(static_cast<unsigned short>(0));
                resBs->WriteString(std::string_view("1.6.0"));
                resBs->WriteString(std::string_view("1.6.0"));
                resBs->WriteBit(false);
                resBs->Write(static_cast<int>(0));
                gHsState.server->SendPacket(
                    static_cast<unsigned char>(PACKET_ID_RESOURCE_START),
                    peer, resBs, false, PACKET_PRIORITY_HIGH, PACKET_RELIABILITY_RELIABLE_ORDERED);
                gHsState.server->DeallocateNetServerBitStream(resBs);

                sendChatEcho(peer, ElementID(42u), "WELCOME:" + gHsState.clientNick);
                return true;
            }
            return false;
        }
        case PACKET_ID_COMMAND: {
            const int len = bs->GetNumberOfBytesUsed();
            if (len > 0 && len < 1024) {
                std::string cmd(static_cast<std::size_t>(len), '\0');
                if (bs->Read(cmd.data(), len)) {
                    while (!cmd.empty() && cmd.back() == '\0') cmd.pop_back();
                    gHsState.gotCommand = true;
                    gHsState.lastCommand = cmd;
                    sendChatEcho(peer, ElementID(42u), "CMD_REPLY:" + cmd);
                }
            }
            return true;
        }
        default:
            return false;
    }
}

unsigned short StartProtocolHandshakeServer() {
    gHsState = {};
    gHsServer = std::make_unique<mta_port::net::OpenMtaServerNet>();
    gHsState.server = gHsServer.get();
    gHsServer->RegisterPacketHandler(&OnHandshakePacket);
    if (!gHsServer->StartNetwork("127.0.0.1", 0, 16, "Nexus-MTA Test Realm")) {
        return 0;
    }
    return gHsServer->GetBoundPort();
}

void PulseProtocolHandshakeServer() {
    if (gHsServer) gHsServer->DoPulse();
}

bool VerifyProtocolHandshakeServer(std::string& outNick, std::string& outCmd) {
    outNick = gHsState.clientNick;
    outCmd = gHsState.lastCommand;
    return gHsState.gotJoin && gHsState.gotJoinData &&
           gHsState.gotInGameNotice && gHsState.gotInitialDataStream &&
           gHsState.gotCommand;
}

void StopProtocolHandshakeServer() {
    if (gHsServer) {
        gHsServer->StopNetwork();
        gHsServer.reset();
    }
    gHsState.server = nullptr;
}

}  // namespace mta_port::tests
