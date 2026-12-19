/*****************************************************************************
 *  mta_port — Harnais de test serveur CNetServer (TU séparé pour éviter toute
 *  collision de types globaux entre Client/sdk/net/CNet.h et Server/sdk/net/CNetServer.h)
 *  Contient :
 *   1) Harnais écho PACKET_ID_PLAYER_PURESYNC -> PACKET_ID_RETURN_SYNC
 *   2) Harnais protocole handshake MTA complet (miroir bit-à-bit de deathmatch.so)
 *****************************************************************************/
#include "mta_port/open_server_net.hpp"

#define MTA_CLIENT 1
#include <enums/HTTPDownloadType.h>
#include <net/Packets.h>
#include <net/SyncStructures.h>
#include <version.h>

#include <cstring>
#include <memory>
#include <string>
#include <vector>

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
    bool gotPureSync{false};
    bool gotLuaEvent{false};
    unsigned char lastPureSyncTimeCtx{0};
    float lastSyncX{0.0f}, lastSyncY{0.0f}, lastSyncZ{0.0f};
    std::string clientNick;
    std::string lastCommand;
    std::string lastLuaEventName;
    unsigned int lastLuaEventSourceId{0};
    std::string lastLuaEventArg0;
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

                // Envoie PACKET_ID_PLAYER_SPAWN (timeContext = 3)
                NetBitStreamInterface* spawnBs = gHsState.server->AllocateNetServerBitStream(
                    static_cast<unsigned short>(MTA_DM_BITSTREAM_VERSION));
                spawnBs->Write(ElementID(42u));
                spawnBs->Write(static_cast<unsigned char>(0));  // flags
                spawnBs->Write(2495.0f);
                spawnBs->Write(-1686.0f);
                spawnBs->Write(13.5f);
                spawnBs->Write(180.0f);
                spawnBs->Write(static_cast<unsigned short>(0));
                spawnBs->Write(static_cast<unsigned char>(0));
                spawnBs->Write(static_cast<unsigned short>(0));
                spawnBs->Write(ElementID(INVALID_ELEMENT_ID));
                spawnBs->Write(static_cast<unsigned char>(3));  // ucTimeContext
                gHsState.server->SendPacket(
                    static_cast<unsigned char>(PACKET_ID_PLAYER_SPAWN),
                    peer, spawnBs, false, PACKET_PRIORITY_HIGH, PACKET_RELIABILITY_RELIABLE_ORDERED);
                gHsState.server->DeallocateNetServerBitStream(spawnBs);

                // Envoie PACKET_ID_ENTITY_ADD : 1 DUMMY + 1 VEHICLE Infernus (411)
                NetBitStreamInterface* entBs = gHsState.server->AllocateNetServerBitStream(
                    static_cast<unsigned short>(MTA_DM_BITSTREAM_VERSION));
                entBs->WriteCompressed(static_cast<unsigned int>(2));
                // Entité 1 : DUMMY (id=101, parent=100)
                entBs->Write(ElementID(101u));
                entBs->Write(static_cast<unsigned char>(0));  // DUMMY
                entBs->Write(ElementID(100u));
                entBs->Write(static_cast<unsigned char>(0));
                entBs->WriteCompressed(static_cast<unsigned short>(0));
                entBs->WriteBit(false);  // attached
                entBs->WriteBit(true);   // collisions
                entBs->WriteBit(true);   // callProp
                entBs->WriteCompressed(static_cast<unsigned short>(0));  // customData (unsigned short)
                entBs->WriteCompressed(static_cast<unsigned short>(0)); // nameLen
                entBs->Write(static_cast<unsigned char>(1));  // syncTimeCtx
                const std::string dummyType = "map";
                entBs->WriteCompressed(static_cast<unsigned short>(dummyType.size()));
                entBs->Write(dummyType.data(), static_cast<int>(dummyType.size()));
                entBs->WriteBit(false);  // no pos

                // Entité 2 : VEHICLE Infernus (id=200, model=411, pos=(2492,-1675,13.5), RGB(220,40,60))
                entBs->Write(ElementID(200u));
                entBs->Write(static_cast<unsigned char>(2));  // VEHICLE
                entBs->Write(ElementID(101u));
                entBs->Write(static_cast<unsigned char>(0));
                entBs->WriteCompressed(static_cast<unsigned short>(0));
                entBs->WriteBit(false);
                entBs->WriteBit(true);
                entBs->WriteBit(true);
                entBs->WriteCompressed(static_cast<unsigned short>(0));
                const std::string vehName = "GroveInfernus";
                entBs->WriteCompressed(static_cast<unsigned short>(vehName.size()));
                entBs->Write(vehName.data(), static_cast<int>(vehName.size()));
                entBs->Write(static_cast<unsigned char>(1));  // syncTimeCtx

                SPositionSync vPos(false);
                vPos.data.vecPosition = CVector(2492.0f, -1675.0f, 13.5f);
                entBs->Write(&vPos);
                SRotationDegreesSync vRot(false);
                vRot.data.vecRotation = CVector(0.0f, 0.0f, 90.0f);
                entBs->Write(&vRot);
                entBs->Write(static_cast<uint16_t>(411u));
                SVehicleHealthSync vHp{};
                vHp.data.fValue = 1000.0f;
                entBs->Write(&vHp);
                unsigned char blowState = 0;
                entBs->WriteBits(reinterpret_cast<const char*>(&blowState), 2);
                unsigned char numColsMinus1 = 0;  // 1 couleur
                entBs->WriteBits(reinterpret_cast<const char*>(&numColsMinus1), 2);
                entBs->Write(static_cast<unsigned char>(220));
                entBs->Write(static_cast<unsigned char>(40));
                entBs->Write(static_cast<unsigned char>(60));
                SPaintjobSync pj{};
                pj.data.ucPaintjob = 3;
                entBs->Write(&pj);
                SVehicleDamageSync dmg(true, true, true, true, false);
                dmg.data = {};
                entBs->Write(&dmg);
                entBs->Write(static_cast<unsigned char>(255));
                entBs->Write(static_cast<unsigned char>(255));
                SDoorOpenRatioSync door{};
                door.data.fRatio = 0.0f;
                for (int d = 0; d < 6; ++d) entBs->Write(&door);
                entBs->Write(static_cast<unsigned char>(0));  // 0 upgrades
                const char plate[8] = {'N', 'E', 'X', 'U', 'S', 'M', 'P', 0};
                entBs->Write(plate, 8);
                SOverrideLightsSync ol{};
                ol.data.ucOverride = 0;
                entBs->Write(&ol);
                for (int f = 0; f < 12; ++f) entBs->WriteBit(false);
                SEntityAlphaSync alpha{};
                alpha.data.ucAlpha = 255;
                entBs->Write(&alpha);
                entBs->WriteBit(false);  // headlightColor
                entBs->WriteBit(false);  // handling
                entBs->WriteBit(false);  // sirens
                gHsState.server->SendPacket(
                    static_cast<unsigned char>(PACKET_ID_ENTITY_ADD),
                    peer, entBs, false, PACKET_PRIORITY_HIGH, PACKET_RELIABILITY_RELIABLE_ORDERED);
                gHsState.server->DeallocateNetServerBitStream(entBs);

                // Envoie PACKET_ID_LUA_EVENT ("onNexusServerReady", source=42, args=["GroveStreetRP", 411])
                NetBitStreamInterface* evBs = gHsState.server->AllocateNetServerBitStream(
                    static_cast<unsigned short>(MTA_DM_BITSTREAM_VERSION));
                const std::string evName = "onNexusServerReady";
                evBs->WriteCompressed(static_cast<unsigned short>(evName.size()));
                evBs->WriteStringCharacters(std::string_view(evName));
                evBs->Write(ElementID(42u));
                evBs->WriteCompressed(static_cast<unsigned int>(2));
                SLuaTypeSync tStr{};
                tStr.data.ucType = 4;  // LUA_TSTRING
                evBs->Write(&tStr);
                const std::string a0 = "GroveStreetRP";
                evBs->WriteCompressed(static_cast<unsigned short>(a0.size()));
                evBs->Write(a0.data(), static_cast<int>(a0.size()));
                SLuaTypeSync tNum{};
                tNum.data.ucType = 3;  // LUA_TNUMBER
                evBs->Write(&tNum);
                evBs->WriteBit(false);  // int
                evBs->WriteCompressed(static_cast<int>(411));
                gHsState.server->SendPacket(
                    static_cast<unsigned char>(PACKET_ID_LUA_EVENT),
                    peer, evBs, false, PACKET_PRIORITY_HIGH, PACKET_RELIABILITY_RELIABLE_ORDERED);
                gHsState.server->DeallocateNetServerBitStream(evBs);

                sendChatEcho(peer, ElementID(42u), "WELCOME:" + gHsState.clientNick);
                return true;
            }
            return false;
        }
        case PACKET_ID_PLAYER_PURESYNC: {
            unsigned char timeCtx = 0;
            SFullKeysyncSync keys{};
            SPlayerPuresyncFlags flags{};
            SPositionSync pos(false);
            SPedRotationSync rot{};
            SPlayerHealthSync hp{};
            SPlayerArmorSync ar{};
            SCameraRotationSync camRot{};
            if (!bs->Read(timeCtx) || !bs->Read(&keys) || !bs->Read(&flags) ||
                !bs->Read(&pos) || !bs->Read(&rot)) {
                return false;
            }
            if (flags.data.bSyncingVelocity) {
                SVelocitySync vel{};
                if (!bs->Read(&vel)) return false;
            }
            if (!bs->Read(&hp) || !bs->Read(&ar) || !bs->Read(&camRot)) {
                return false;
            }
            gHsState.gotPureSync = true;
            gHsState.lastPureSyncTimeCtx = timeCtx;
            gHsState.lastSyncX = pos.data.vecPosition.fX;
            gHsState.lastSyncY = pos.data.vecPosition.fY;
            gHsState.lastSyncZ = pos.data.vecPosition.fZ;
            return true;
        }
        case PACKET_ID_LUA_EVENT: {
            unsigned short nameLen = 0;
            std::string evName;
            ElementID srcId;
            unsigned int numArgs = 0;
            if (!bs->ReadCompressed(nameLen) || !bs->ReadStringCharacters(evName, nameLen) ||
                !bs->Read(srcId) || !bs->ReadCompressed(numArgs)) {
                return false;
            }
            std::string firstArg;
            for (unsigned int a = 0; a < numArgs; ++a) {
                SLuaTypeSync tp{};
                if (!bs->Read(&tp)) return false;
                if (tp.data.ucType == 4) {
                    unsigned short sl = 0;
                    if (!bs->ReadCompressed(sl)) return false;
                    std::string s(sl, '\0');
                    if (sl > 0 && !bs->Read(s.data(), sl)) return false;
                    if (a == 0) firstArg = s;
                }
            }
            gHsState.gotLuaEvent = true;
            gHsState.lastLuaEventName = evName;
            gHsState.lastLuaEventSourceId = srcId.Value();
            gHsState.lastLuaEventArg0 = firstArg;
            sendChatEcho(peer, ElementID(42u), "LUA_EVT_ACK:" + evName + ":" + firstArg);

            // Teste également PACKET_ID_ENTITY_REMOVE sur le véhicule 200
            if (evName == "onNexusRadialAction") {
                NetBitStreamInterface* remBs = gHsState.server->AllocateNetServerBitStream(
                    static_cast<unsigned short>(MTA_DM_BITSTREAM_VERSION));
                remBs->Write(ElementID(200u));
                gHsState.server->SendPacket(
                    static_cast<unsigned char>(PACKET_ID_ENTITY_REMOVE),
                    peer, remBs, false, PACKET_PRIORITY_HIGH, PACKET_RELIABILITY_RELIABLE_ORDERED);
                gHsState.server->DeallocateNetServerBitStream(remBs);
            }
            return true;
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

bool VerifyProtocolSyncAndEventsServer(
    unsigned char& outTimeCtx,
    float& outX,
    float& outY,
    float& outZ,
    std::string& outEvName,
    unsigned int& outEvSrcId,
    std::string& outEvArg0) {
    outTimeCtx = gHsState.lastPureSyncTimeCtx;
    outX = gHsState.lastSyncX;
    outY = gHsState.lastSyncY;
    outZ = gHsState.lastSyncZ;
    outEvName = gHsState.lastLuaEventName;
    outEvSrcId = gHsState.lastLuaEventSourceId;
    outEvArg0 = gHsState.lastLuaEventArg0;
    return gHsState.gotPureSync && gHsState.gotLuaEvent;
}

void StopProtocolHandshakeServer() {
    if (gHsServer) {
        gHsServer->StopNetwork();
        gHsServer.reset();
    }
    gHsState.server = nullptr;
}

}  // namespace mta_port::tests
