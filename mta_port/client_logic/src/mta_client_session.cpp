/*****************************************************************************
 *  mta_port/client_logic — Implémentation de la session client MTA:SA réelle
 *  Conforme bit-à-bit aux paquets de upstream/mtasa-blue/Server/mods/deathmatch :
 *    - Handshake 4 étapes (JOIN -> MOD_NAME -> JOINDATA -> JOIN_COMPLETE -> RPC -> JOINEDGAME)
 *    - PACKET_ID_ENTITY_ADD / PACKET_ID_ENTITY_REMOVE (véhicules, objets, peds, dummies, etc.)
 *    - PACKET_ID_PLAYER_LIST / PACKET_ID_PLAYER_SPAWN / PACKET_ID_PLAYER_QUIT
 *    - PACKET_ID_PLAYER_PURESYNC (TX client->serveur & RX serveur->client)
 *    - PACKET_ID_VEHICLE_PURESYNC (RX serveur->client)
 *    - PACKET_ID_LUA_EVENT (triggerClientEvent RX & triggerServerEvent TX)
 *    - PACKET_ID_RESOURCE_START / RESOURCE_STOP / CHAT_ECHO / COMMAND
 *  Licence : GNU GPLv3
 *****************************************************************************/
#define MTA_CLIENT 1

#include "mta_port/mta_client_session.hpp"

#include <enums/HTTPDownloadType.h>
#include <net/SyncStructures.h>
#include <version.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <sstream>

namespace mta_port::client_logic {

namespace {

// Pointeur actif pour le callback C PPACKETHANDLER de Client/sdk/net/CNet.h
MtaClientSession* gActiveSession = nullptr;
std::mutex gRouterMutex;

constexpr unsigned char kRpcPlayerInGameNotice = 0;
constexpr unsigned char kRpcInitialDataStream = 1;
constexpr unsigned char kGameVersionEu10 = 5;  // eGameVersion::VERSION_EU_10
constexpr float kPi = 3.14159265f;
constexpr float kRadToDeg = 180.0f / kPi;

// Types Lua bit-à-bit alignés sur Server/mods/deathmatch/logic/lua/CLuaArgument.h
constexpr unsigned char kLuaTNil = 0;
constexpr unsigned char kLuaTBoolean = 1;
constexpr unsigned char kLuaTLightUserdata = 2;
constexpr unsigned char kLuaTNumber = 3;
constexpr unsigned char kLuaTString = 4;
constexpr unsigned char kLuaTTable = 5;
constexpr unsigned char kLuaTUserdata = 7;
constexpr unsigned char kLuaTTableRef = 9;
constexpr unsigned char kLuaTStringLong = 10;

// Helpers exacts issus de upstream/mtasa-blue/Server/mods/deathmatch/logic/CVehicleManager.cpp
bool vehicleHasTurret(uint16_t model) {
    return model == 407 || model == 432 || model == 601;
}

bool vehicleHasAdjustableProperty(uint16_t model) {
    switch (model) {
        case 406: case 443: case 486: case 520: case 524:
        case 525: case 530: case 531: case 592:
            return true;
        default:
            return false;
    }
}

bool vehicleIsTrain(uint16_t model) {
    switch (model) {
        case 449: case 537: case 538: case 569: case 570: case 590:
            return true;
        default:
            return false;
    }
}

bool vehicleHasDamageModel(uint16_t model) {
    if (model < 400 || model > 611) return false;
    // Exclut bateaux, motos/BMX et trains (identique à CVehicleManager::HasDamageModel)
    switch (model) {
        // Boats
        case 430: case 446: case 452: case 453: case 454:
        case 472: case 473: case 484: case 493: case 595:
        // Bikes & BMX
        case 448: case 461: case 462: case 463: case 468:
        case 481: case 509: case 510: case 521: case 522:
        case 523: case 581: case 586:
        // Trains
        case 449: case 537: case 538: case 569: case 570: case 590:
            return false;
        default:
            return true;
    }
}

bool vehicleHasDoors(uint16_t model) {
    if (!vehicleHasDamageModel(model)) return false;
    switch (model) {
        case 424: // VT_BFINJECT
        case 441: // VT_RCBANDIT
        case 457: // VT_CADDY
        case 465: // VT_RCRAIDER
        case 485: // VT_BAGGAGE
        case 486: // VT_DOZER
        case 501: // VT_RCGOBLIN
        case 504: // VT_BLOODRA
        case 530: // VT_FORKLIFT
        case 531: // VT_TRACTOR
        case 564: // VT_RCTIGER
        case 568: // VT_BANDITO
        case 571: // VT_KART
        case 572: // VT_MOWER
        case 594: // VT_RCCAM
            return false;
        default:
            return true;
    }
}

std::string escapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) >= 0x20u) out += c;
                break;
        }
    }
    return out;
}

std::string formatDoubleCompact(double v) {
    const double rounded = std::round(v);
    if (std::abs(v - rounded) < 1e-9 && std::abs(v) < 1e15) {
        return std::to_string(static_cast<long long>(rounded));
    }
    std::ostringstream oss;
    oss << std::setprecision(9) << v;
    return oss.str();
}

// Décode un CLuaArgument conforme à Server/mods/deathmatch/logic/lua/CLuaArgument.cpp:440-596
bool readLuaArgument(NetBitStreamInterface& bs, std::string& outString, unsigned int depth = 0);

bool readLuaArguments(NetBitStreamInterface& bs, std::vector<std::string>& outArgs, unsigned int depth = 0) {
    if (depth > 16) return false;
    unsigned int numArgs = 0;
    if (!bs.ReadCompressed(numArgs)) return false;
    const int unread = bs.GetNumberOfUnreadBits();
    if (unread < 0 || numArgs > static_cast<unsigned int>(unread) / 4u) return false;
    outArgs.reserve(outArgs.size() + std::min<unsigned int>(numArgs, 64u));
    for (unsigned int i = 0; i < numArgs; ++i) {
        std::string val;
        if (!readLuaArgument(bs, val, depth + 1)) return false;
        outArgs.push_back(std::move(val));
    }
    return true;
}

bool readLuaArgument(NetBitStreamInterface& bs, std::string& outString, unsigned int depth) {
    if (depth > 16) return false;
    SLuaTypeSync type{};
    type.data.ucType = 0;
    if (!bs.Read(&type)) return false;

    switch (type.data.ucType) {
        case kLuaTNil:
            outString = "nil";
            return true;

        case kLuaTBoolean: {
            bool b = false;
            if (!bs.ReadBit(b)) return false;
            outString = b ? "true" : "false";
            return true;
        }

        case kLuaTNumber: {
            bool isFloat = false;
            if (!bs.ReadBit(isFloat)) return false;
            if (isFloat) {
                bool isDouble = false;
                if (!bs.ReadBit(isDouble)) return false;
                if (isDouble) {
                    double d = 0.0;
                    if (!bs.Read(d)) return false;
                    outString = formatDoubleCompact(d);
                } else {
                    float f = 0.0f;
                    if (!bs.Read(f)) return false;
                    outString = formatDoubleCompact(static_cast<double>(f));
                }
            } else {
                int iNum = 0;
                if (!bs.ReadCompressed(iNum)) return false;
                outString = std::to_string(iNum);
            }
            return true;
        }

        case kLuaTString: {
            unsigned short len = 0;
            if (!bs.ReadCompressed(len)) return false;
            if (len == 0) {
                outString.clear();
                return true;
            }
            if (!bs.CanReadNumberOfBytes(len)) return false;
            std::string s(len, '\0');
            if (!bs.Read(s.data(), len)) return false;
            outString = std::move(s);
            return true;
        }

        case kLuaTStringLong: {
            unsigned int len = 0;
            if (!bs.ReadCompressed(len)) return false;
            if (len == 0) {
                outString.clear();
                return true;
            }
            if (len > 1024u * 1024u || !bs.CanReadNumberOfBytes(static_cast<int>(len))) return false;
            bs.AlignReadToByteBoundary();
            std::string s(len, '\0');
            if (!bs.Read(s.data(), static_cast<int>(len))) return false;
            outString = std::move(s);
            return true;
        }

        case kLuaTLightUserdata:
        case kLuaTUserdata: {
            ElementID eid;
            if (!bs.Read(eid)) return false;
            outString = "element#" + std::to_string(eid.Value());
            return true;
        }

        case kLuaTTable: {
            std::vector<std::string> kv;
            if (!readLuaArguments(bs, kv, depth + 1)) return false;
            std::ostringstream oss;
            oss << "{";
            for (std::size_t i = 0; i + 1 < kv.size(); i += 2) {
                if (i > 0) oss << ",";
                oss << kv[i] << "=" << kv[i + 1];
            }
            oss << "}";
            outString = oss.str();
            return true;
        }

        case kLuaTTableRef: {
            unsigned long refId = 0;
            if (!bs.ReadCompressed(refId)) return false;
            outString = "tableref#" + std::to_string(refId);
            return true;
        }

        default:
            return false;
    }
}

void writeLuaStringArguments(NetBitStreamInterface& bs, const std::vector<std::string>& args) {
    const unsigned int count = static_cast<unsigned int>(args.size());
    bs.WriteCompressed(count);
    for (const auto& arg : args) {
        SLuaTypeSync type{};
        if (arg.size() <= 65535u) {
            type.data.ucType = kLuaTString;
            bs.Write(&type);
            const auto len = static_cast<unsigned short>(arg.size());
            bs.WriteCompressed(len);
            if (len > 0) {
                bs.Write(arg.data(), len);
            }
        } else {
            type.data.ucType = kLuaTStringLong;
            bs.Write(&type);
            const auto len = static_cast<unsigned int>(arg.size());
            bs.WriteCompressed(len);
            bs.AlignWriteToByteBoundary();
            bs.Write(arg.data(), static_cast<int>(len));
        }
    }
}

}  // namespace

const char* MtaSessionStatusToString(MtaSessionStatus status) {
    switch (status) {
        case MtaSessionStatus::DISCONNECTED: return "DISCONNECTED";
        case MtaSessionStatus::CONNECTING: return "CONNECTING";
        case MtaSessionStatus::CONNECTED: return "CONNECTED";
        case MtaSessionStatus::JOINING: return "JOINING";
        case MtaSessionStatus::JOINED: return "JOINED";
        default: return "UNKNOWN";
    }
}

MtaClientSession::MtaClientSession()
    : m_luaManager(
          m_elements,
          m_zones,
          [this](const ClientChatLine& line) { appendChatLineLocked(line); },
          [this](const std::string& ev, ElementID src, const std::vector<std::string>& args) {
              // Véritable PACKET_ID_LUA_EVENT vers mta-server64 (triggerServerEvent)
              sendServerEvent(ev, src, args);
          }),
      m_resourceManager(m_elements, m_luaManager) {}

MtaClientSession::~MtaClientSession() {
    disconnect();
}

bool MtaClientSession::StaticPacketRouter(unsigned char ucPacketID, NetBitStreamInterface& bitStream) {
    MtaClientSession* sess = nullptr;
    {
        std::lock_guard<std::mutex> lock(gRouterMutex);
        sess = gActiveSession;
    }
    return sess ? sess->handleIncomingPacket(ucPacketID, bitStream) : false;
}

bool MtaClientSession::connect(
    const std::string& host,
    unsigned short port,
    const std::string& nickname,
    const std::string& password) {
    disconnect();

    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    m_host = host;
    m_port = port;
    m_nick = nickname.empty() ? "AndroidPlayer" : nickname.substr(0, MAX_PLAYER_NICK_LENGTH);
    m_password = password;
    m_modName.clear();
    m_serverName.clear();
    m_serverVersionText.clear();
    m_serverVersionSortable.clear();
    m_disconnectReason.clear();
    m_localPlayerId = INVALID_ELEMENT_ID;
    m_rootElementId = INVALID_ELEMENT_ID;
    m_localSyncTimeContext = 1;
    m_pendingSpawn = {};
    m_chatLog.clear();
    m_recentLuaEvents.clear();
    m_stats = {};
    m_resourceManager.reset();
    m_luaManager.reset();
    m_elements.reset();

    {
        std::lock_guard<std::mutex> rlock(gRouterMutex);
        gActiveSession = this;
    }
    m_net.RegisterPacketHandler(&MtaClientSession::StaticPacketRouter);
    if (!m_net.StartNetwork(m_host.c_str(), m_port)) {
        m_status = MtaSessionStatus::DISCONNECTED;
        m_disconnectReason = "Impossible d'ouvrir le socket UDP vers " + m_host + ":" + std::to_string(m_port);
        return false;
    }

    m_status = MtaSessionStatus::CONNECTING;
    m_lastJoinAttempt = std::chrono::steady_clock::now();
    sendPlayerJoinPacket();
    return true;
}

void MtaClientSession::disconnect() {
    {
        std::lock_guard<std::recursive_mutex> lock(m_mutex);
        if (m_status != MtaSessionStatus::DISCONNECTED && m_net.IsConnected()) {
            NetBitStreamInterface* bs = m_net.AllocateNetBitStream();
            if (bs) {
                m_net.SendPacket(
                    static_cast<unsigned char>(PACKET_ID_PLAYER_QUIT),
                    bs, PACKET_PRIORITY_HIGH, PACKET_RELIABILITY_RELIABLE_ORDERED);
                m_net.DeallocateNetBitStream(bs);
            }
        }
        m_net.StopNetwork();
        m_status = MtaSessionStatus::DISCONNECTED;
    }
    std::lock_guard<std::mutex> rlock(gRouterMutex);
    if (gActiveSession == this) {
        gActiveSession = nullptr;
    }
}

void MtaClientSession::pulse() {
    {
        std::lock_guard<std::recursive_mutex> lock(m_mutex);
        if (m_status == MtaSessionStatus::DISCONNECTED) {
            return;
        }
        // Renvoie PACKET_ID_PLAYER_JOIN toutes les 250 ms tant que MOD_NAME n'est pas reçu
        if (m_status == MtaSessionStatus::CONNECTING && m_modName.empty()) {
            const auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - m_lastJoinAttempt).count() >= 250) {
                m_lastJoinAttempt = now;
                sendPlayerJoinPacket();
            }
        }
    }
    // DoPulse() rappelle StaticPacketRouter() -> verrouillé dans handleIncomingPacket()
    m_net.DoPulse();
}

void MtaClientSession::sendPlayerJoinPacket() {
    NetBitStreamInterface* bs = m_net.AllocateNetBitStream();
    if (!bs) return;
    if (m_net.SendPacket(
            static_cast<unsigned char>(PACKET_ID_PLAYER_JOIN),
            bs, PACKET_PRIORITY_HIGH, PACKET_RELIABILITY_RELIABLE_ORDERED)) {
        m_stats.packetsSent += 1;
    }
    m_net.DeallocateNetBitStream(bs);
}

void MtaClientSession::sendPlayerJoinDataPacket() {
    // Conforme bit-à-bit à Client/mods/deathmatch/logic/CClientGame.cpp:687-730
    // et Server/mods/deathmatch/logic/packets/CPlayerJoinDataPacket.cpp:15-38
    NetBitStreamInterface* bs = m_net.AllocateNetBitStream();
    if (!bs) return;

    SharedUtil::MD5 passwordMd5{};
    std::memset(passwordMd5.data, 0, sizeof(passwordMd5.data));
    if (!m_password.empty()) {
        SharedUtil::CMD5Hasher hasher;
        hasher.Calculate(m_password.c_str(), m_password.size(), passwordMd5);
    }

    bs->Write(static_cast<unsigned short>(MTA_DM_NETCODE_VERSION));
    bs->Write(static_cast<unsigned short>(MTA_DM_VERSION));
    bs->Write(static_cast<unsigned short>(MTA_DM_BITSTREAM_VERSION));

    SString strPlayerVersion(
        "%d.%d.%d-%d.%05d.%d",
        MTASA_VERSION_MAJOR,
        MTASA_VERSION_MINOR,
        MTASA_VERSION_MAINTENANCE,
        MTASA_VERSION_TYPE,
        MTASA_VERSION_BUILD,
        static_cast<int>(m_net.GetNetRev()));
    bs->WriteString(std::string_view(strPlayerVersion.c_str(), strPlayerVersion.size()));

    // bOptionalUpdateInfoRequired = false
    bs->WriteBit(false);

    // ucGameVersion (VERSION_EU_10)
    bs->Write(kGameVersionEu10);

    // Nickname paddé sur exactement MAX_PLAYER_NICK_LENGTH (22) octets
    std::array<char, MAX_PLAYER_NICK_LENGTH> nickBuf{};
    const std::size_t copyLen = std::min(m_nick.size(), nickBuf.size());
    std::memcpy(nickBuf.data(), m_nick.data(), copyLen);
    bs->Write(nickBuf.data(), static_cast<int>(nickBuf.size()));

    // MD5 mot de passe (16 octets)
    bs->Write(reinterpret_cast<const char*>(passwordMd5.data), static_cast<int>(sizeof(passwordMd5.data)));

    // Community data réservée (32 octets à zéro)
    std::array<char, MAX_SERIAL_LENGTH> communityData{};
    bs->Write(communityData.data(), static_cast<int>(communityData.size()));

    if (m_net.SendPacket(
            static_cast<unsigned char>(PACKET_ID_PLAYER_JOINDATA),
            bs, PACKET_PRIORITY_HIGH, PACKET_RELIABILITY_RELIABLE_ORDERED)) {
        m_stats.packetsSent += 1;
    }
    m_net.DeallocateNetBitStream(bs);
}

void MtaClientSession::sendRpcPacket(unsigned char rpcId) {
    NetBitStreamInterface* bs = m_net.AllocateNetBitStream();
    if (!bs) return;
    bs->Write(rpcId);
    if (m_net.SendPacket(
            static_cast<unsigned char>(PACKET_ID_RPC),
            bs, PACKET_PRIORITY_HIGH, PACKET_RELIABILITY_RELIABLE_ORDERED)) {
        m_stats.packetsSent += 1;
    }
    m_net.DeallocateNetBitStream(bs);
}

bool MtaClientSession::sendCommand(const std::string& commandLine) {
    std::string cleaned = commandLine;
    while (!cleaned.empty() && cleaned.front() == '/') {
        cleaned.erase(cleaned.begin());
    }
    if (cleaned.empty()) return false;

    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    // Exécute d'abord les commandes client Lua 5.1 locales
    m_luaManager.executeCommand(cleaned);

    if (m_status != MtaSessionStatus::JOINED || !m_net.IsConnected()) {
        return false;
    }

    // Conforme à Server/mods/deathmatch/logic/packets/CCommandPacket.cpp
    NetBitStreamInterface* bs = m_net.AllocateNetBitStream();
    if (!bs) return false;
    bs->Write(cleaned.data(), static_cast<int>(cleaned.size()));
    const bool ok = m_net.SendPacket(
        static_cast<unsigned char>(PACKET_ID_COMMAND),
        bs, PACKET_PRIORITY_HIGH, PACKET_RELIABILITY_RELIABLE_ORDERED);
    if (ok) m_stats.packetsSent += 1;
    m_net.DeallocateNetBitStream(bs);
    return ok;
}

bool MtaClientSession::sendChatMessage(const std::string& message) {
    if (message.empty()) return false;
    if (message[0] == '/') {
        return sendCommand(message.substr(1));
    }
    return sendCommand("say " + message);
}

bool MtaClientSession::sendServerEvent(
    const std::string& eventName,
    ElementID sourceId,
    const std::vector<std::string>& args) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (eventName.empty() || eventName.size() >= (MAX_EVENT_NAME_LENGTH - 1)) {
        return false;
    }
    if (m_status != MtaSessionStatus::JOINED || !m_net.IsConnected()) {
        return false;
    }

    // Garantit un ElementID côté serveur (< MAX_SERVER_ELEMENTS) conforme à bitstream.h:387
    ElementID wireSourceId = sourceId;
    if (wireSourceId == INVALID_ELEMENT_ID || wireSourceId.Value() >= MAX_SERVER_ELEMENTS) {
        wireSourceId = (m_localPlayerId != INVALID_ELEMENT_ID && m_localPlayerId.Value() < MAX_SERVER_ELEMENTS)
            ? m_localPlayerId
            : m_rootElementId;
    }
    if (wireSourceId == INVALID_ELEMENT_ID || wireSourceId.Value() >= MAX_SERVER_ELEMENTS) {
        return false;
    }

    // Conforme bit-à-bit à Server/mods/deathmatch/logic/packets/CLuaEventPacket.cpp
    NetBitStreamInterface* bs = m_net.AllocateNetBitStream();
    if (!bs) return false;

    const auto nameLen = static_cast<unsigned short>(eventName.size());
    bs->WriteCompressed(nameLen);
    bs->WriteStringCharacters(std::string_view(eventName.data(), nameLen));
    bs->Write(wireSourceId);
    writeLuaStringArguments(*bs, args);

    const bool ok = m_net.SendPacket(
        static_cast<unsigned char>(PACKET_ID_LUA_EVENT),
        bs, PACKET_PRIORITY_HIGH, PACKET_RELIABILITY_RELIABLE_ORDERED);
    if (ok) {
        m_stats.packetsSent += 1;
        m_stats.luaEventsSent += 1;
    }
    m_net.DeallocateNetBitStream(bs);
    return ok;
}

bool MtaClientSession::sendPlayerPureSync(
    float x, float y, float z,
    float rotRad,
    float vx, float vy, float vz,
    float camYawRad, float camPitchRad,
    float health, float armor) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    if (m_status != MtaSessionStatus::JOINED || !m_net.IsConnected()) {
        return false;
    }

    // Met à jour immédiatement l'entité locale
    if (CClientEntity* local = m_elements.localPlayer()) {
        local->SetPosition(CVector(x, y, z));
        local->SetRotation(CVector(0.0f, 0.0f, rotRad * kRadToDeg));
        local->SetHealth(health);
        local->SetArmor(armor);
    }

    // Conforme bit-à-bit à Server/mods/deathmatch/logic/packets/CPlayerPuresyncPacket.cpp::Read()
    // et CSimPlayerPuresyncPacket.cpp::Read()
    NetBitStreamInterface* bs = m_net.AllocateNetBitStream();
    if (!bs) return false;

    // 1. Time context
    bs->Write(m_localSyncTimeContext);

    // 2. Full keysync (zéro-initialisé)
    SFullKeysyncSync keys{};
    std::memset(&keys.data, 0, sizeof(keys.data));
    bs->Write(&keys);

    // 3. Flags (15 bits, zéro-initialisé)
    SPlayerPuresyncFlags flags{};
    std::memset(&flags.data, 0, sizeof(flags.data));
    const bool hasVelocity = (vx * vx + vy * vy + vz * vz) > 1e-6f;
    flags.data.bIsOnGround = true;
    flags.data.bSyncingVelocity = hasVelocity;
    flags.data.bHasContact = false;
    flags.data.bHasAWeapon = false;
    bs->Write(&flags);

    // 4. Position
    SPositionSync position(false);
    position.data.vecPosition = CVector(x, y, z);
    bs->Write(&position);

    // 5. Ped rotation (radians dans [-pi, pi])
    float wrappedRot = std::fmod(rotRad, 2.0f * kPi);
    if (wrappedRot > kPi) wrappedRot -= 2.0f * kPi;
    if (wrappedRot < -kPi) wrappedRot += 2.0f * kPi;
    SPedRotationSync rotation{};
    rotation.data.fRotation = wrappedRot;
    bs->Write(&rotation);

    // 6. Velocity (optionnelle)
    if (hasVelocity) {
        SVelocitySync vel{};
        vel.data.vecVelocity = CVector(vx, vy, vz);
        bs->Write(&vel);
    }

    // 7. Health & Armor
    SPlayerHealthSync hpSync{};
    hpSync.data.fValue = std::clamp(health, 0.0f, 200.0f);
    bs->Write(&hpSync);

    SPlayerArmorSync arSync{};
    arSync.data.fValue = std::clamp(armor, 0.0f, 100.0f);
    bs->Write(&arSync);

    // 8. Camera rotation (yaw)
    SCameraRotationSync camRot{};
    camRot.data.fRotation = camYawRad;
    bs->Write(&camRot);

    // 9. Camera orientation (inverse exact de Shared/mods/deathmatch/logic/Utils.cpp:ReadCameraOrientation)
    float wrappedCamYaw = std::fmod(camYawRad, 2.0f * kPi);
    if (wrappedCamYaw > kPi) wrappedCamYaw -= 2.0f * kPi;
    if (wrappedCamYaw < -kPi) wrappedCamYaw += 2.0f * kPi;
    const float clampedPitch = std::clamp(camPitchRad, -kPi * 0.49f, kPi * 0.49f);

    SFloatAsBitsSync<8> camAngleSync(-kPi, kPi, false);
    camAngleSync.data.fValue = wrappedCamYaw;
    bs->Write(&camAngleSync);
    camAngleSync.data.fValue = clampedPitch;
    bs->Write(&camAngleSync);

    bs->WriteBit(false);  // bUseAbsolutePosition = false (offset relatif)
    unsigned char rangeIdx = 0;  // bitCountTable[0] = {3 bits, +-4.0f}
    bs->WriteBits(reinterpret_cast<const char*>(&rangeIdx), 2);
    SFloatAsBitsSyncBase camOffset(3, -4.0f, 4.0f, false);
    camOffset.data.fValue = 0.0f;
    bs->Write(&camOffset);
    bs->Write(&camOffset);
    bs->Write(&camOffset);

    // 10. Pas d'arme (bHasAWeapon == false) et pas d'info de dégâts
    bs->WriteBit(false);

    const bool ok = m_net.SendPacket(
        static_cast<unsigned char>(PACKET_ID_PLAYER_PURESYNC),
        bs, PACKET_PRIORITY_MEDIUM, PACKET_RELIABILITY_UNRELIABLE_SEQUENCED);
    if (ok) {
        m_stats.packetsSent += 1;
        m_stats.pureSyncsSent += 1;
    }
    m_net.DeallocateNetBitStream(bs);
    return ok;
}

bool MtaClientSession::handleIncomingPacket(unsigned char ucPacketID, NetBitStreamInterface& bitStream) {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    m_stats.packetsReceived += 1;

    switch (static_cast<ePacketID>(ucPacketID)) {
        case PACKET_ID_MOD_NAME:
            onPacketModName(bitStream);
            return true;
        case PACKET_ID_SERVER_JOIN_COMPLETE:
            onPacketServerConnectComplete(bitStream);
            return true;
        case PACKET_ID_SERVER_JOINEDGAME:
            onPacketServerJoinedGame(bitStream);
            return true;
        case PACKET_ID_SERVER_DISCONNECTED:
            onPacketServerDisconnected(bitStream);
            return true;
        case PACKET_ID_CHAT_ECHO:
            onPacketChatEcho(bitStream);
            return true;
        case PACKET_ID_CONSOLE_ECHO:
            onPacketConsoleEcho(bitStream);
            return true;
        case PACKET_ID_DEBUG_ECHO:
            onPacketDebugEcho(bitStream);
            return true;
        case PACKET_ID_PLAYER_LIST:
            onPacketPlayerList(bitStream);
            return true;
        case PACKET_ID_PLAYER_SPAWN:
            onPacketPlayerSpawn(bitStream);
            return true;
        case PACKET_ID_PLAYER_QUIT:
            onPacketPlayerQuit(bitStream);
            return true;
        case PACKET_ID_PLAYER_PURESYNC:
            onPacketPlayerPureSync(bitStream);
            return true;
        case PACKET_ID_PLAYER_VEHICLE_PURESYNC:
            onPacketVehiclePureSync(bitStream);
            return true;
        case PACKET_ID_LUA_EVENT:
            onPacketLuaEvent(bitStream);
            return true;
        case PACKET_ID_RESOURCE_START:
            onPacketResourceStart(bitStream);
            return true;
        case PACKET_ID_RESOURCE_STOP:
            onPacketResourceStop(bitStream);
            return true;
        case PACKET_ID_ENTITY_ADD:
            onPacketEntityAdd(bitStream);
            return true;
        case PACKET_ID_ENTITY_REMOVE:
            onPacketEntityRemove(bitStream);
            return true;
        default:
            return false;
    }
}

void MtaClientSession::onPacketModName(NetBitStreamInterface& bitStream) {
    unsigned short serverBsVer = 0;
    std::string modName;
    if (!bitStream.Read(serverBsVer) || !bitStream.ReadString(modName)) {
        return;
    }
    m_net.SetServerBitStreamVersion(serverBsVer);
    m_modName = modName;
    if (m_status == MtaSessionStatus::CONNECTING) {
        sendPlayerJoinDataPacket();
    }
}

void MtaClientSession::onPacketServerConnectComplete(NetBitStreamInterface& bitStream) {
    std::string connText;
    std::string sortableVer;
    if (!bitStream.ReadString(connText)) {
        return;
    }
    bitStream.ReadString(sortableVer);
    m_serverVersionText = connText;
    m_serverVersionSortable = sortableVer;
    m_status = MtaSessionStatus::JOINING;

    appendChatLineLocked(ClientChatLine{
        "* Connected! [" + m_serverVersionText + "]", 255, 100, 100, false});

    // Étape 5 du handshake réel : envoie RPC PLAYER_INGAME_NOTICE (0)
    sendRpcPacket(kRpcPlayerInGameNotice);
}

void MtaClientSession::onPacketServerJoinedGame(NetBitStreamInterface& bitStream) {
    // Conforme bit-à-bit à Server/mods/deathmatch/logic/packets/CPlayerJoinCompletePacket.cpp
    ElementID playerId;
    uint8_t numPlayers = 0;
    ElementID rootId;
    int enableClientChecks = 0;
    bool voiceEnabled = false;
    SIntegerSync<unsigned char, 2> sampleRate;
    SIntegerSync<unsigned char, 4> voiceQuality;
    unsigned int bitrate = 0;
    bool fakeLagEnabled = false;
    int httpMaxConns = 4;
    unsigned char httpDownloadType = 0;

    if (!bitStream.Read(playerId) ||
        !bitStream.Read(numPlayers) ||
        !bitStream.Read(rootId) ||
        !bitStream.Read(enableClientChecks) ||
        !bitStream.ReadBit(voiceEnabled) ||
        !bitStream.Read(&sampleRate) ||
        !bitStream.Read(&voiceQuality) ||
        !bitStream.ReadCompressed(bitrate) ||
        !bitStream.ReadBit(fakeLagEnabled) ||
        !bitStream.Read(httpMaxConns) ||
        !bitStream.Read(httpDownloadType)) {
        return;
    }

    if (httpDownloadType == HTTPDownloadType::HTTP_DOWNLOAD_ENABLED_PORT) {
        bitStream.Read(m_httpDownloadPort);
    } else if (httpDownloadType == HTTPDownloadType::HTTP_DOWNLOAD_ENABLED_URL) {
        bitStream.Read(m_httpDownloadPort);
        bitStream.ReadString(m_httpDownloadUrl);
    }

    std::string srvName;
    if (bitStream.ReadString(srvName)) {
        m_serverName = srvName;
    }

    m_rootElementId = rootId;
    m_localPlayerId = playerId;
    m_elements.setRootElementId(m_rootElementId);
    CClientEntity* localElem = m_elements.ensureLocalPlayer(m_localPlayerId, m_nick);

    m_status = MtaSessionStatus::JOINED;
    m_luaManager.triggerEvent("onClientPlayerJoin", localElem, {m_nick});

    // Étape 7 du handshake réel : demande le flux initial (entités, ressources, onPlayerJoin serveur)
    sendRpcPacket(kRpcInitialDataStream);
}

void MtaClientSession::onPacketServerDisconnected(NetBitStreamInterface& bitStream) {
    unsigned int discType = 0;
    bitStream.ReadBits(reinterpret_cast<char*>(&discType), 5);
    std::string reason;
    bitStream.ReadString(reason);
    m_disconnectReason = "Déconnecté par le serveur (code=" + std::to_string(discType) +
                         (reason.empty() ? ")" : ": " + reason + ")");
    m_status = MtaSessionStatus::DISCONNECTED;
    m_net.StopNetwork();
}

void MtaClientSession::onPacketChatEcho(NetBitStreamInterface& bitStream) {
    // Conforme bit-à-bit à Client/mods/deathmatch/logic/CPacketHandler.cpp:1420-1445
    unsigned char r = 235, g = 221, b = 178;
    bool colorCoded = false;
    ElementID sourceId;
    unsigned char msgType = 0;
    if (!bitStream.Read(r) || !bitStream.Read(g) || !bitStream.Read(b) || !bitStream.ReadBit(colorCoded)) {
        return;
    }
    if (!bitStream.Read(sourceId) || !bitStream.Read(msgType)) {
        return;
    }

    const int msgLen = bitStream.GetNumberOfBytesUsed() - 7;
    if (msgLen <= 0 || msgLen > 4096) {
        return;
    }
    std::string msg(static_cast<std::size_t>(msgLen), '\0');
    if (!bitStream.Read(msg.data(), msgLen)) {
        return;
    }
    while (!msg.empty() && msg.back() == '\0') msg.pop_back();

    ClientChatLine line{msg, r, g, b, colorCoded};
    appendChatLineLocked(line);
    m_stats.chatMessagesReceived += 1;

    CClientEntity* src = (sourceId != INVALID_ELEMENT_ID) ? m_elements.findById(sourceId) : m_elements.rootElement();
    m_luaManager.triggerEvent("onClientChatMessage", src, {msg, std::to_string(r), std::to_string(g), std::to_string(b)});
}

void MtaClientSession::onPacketConsoleEcho(NetBitStreamInterface& bitStream) {
    const int len = bitStream.GetNumberOfBytesUsed();
    if (len <= 0 || len > 4096) return;
    std::string msg(static_cast<std::size_t>(len), '\0');
    if (!bitStream.Read(msg.data(), len)) return;
    while (!msg.empty() && msg.back() == '\0') msg.pop_back();
    appendChatLineLocked(ClientChatLine{"[CONSOLE] " + msg, 180, 210, 255, false});
}

void MtaClientSession::onPacketDebugEcho(NetBitStreamInterface& bitStream) {
    unsigned char level = 0;
    unsigned char r = 255, g = 255, b = 255;
    if (!bitStream.Read(level)) return;
    if (level == 0 || level == 4) {
        if (!bitStream.Read(r) || !bitStream.Read(g) || !bitStream.Read(b)) return;
    }
    const int unreadBytes = bitStream.GetNumberOfUnreadBits() / 8;
    if (unreadBytes <= 0 || unreadBytes > 2048) return;
    std::string msg(static_cast<std::size_t>(unreadBytes), '\0');
    if (!bitStream.Read(msg.data(), unreadBytes)) return;
    while (!msg.empty() && msg.back() == '\0') msg.pop_back();
    appendChatLineLocked(ClientChatLine{"[DEBUG] " + msg, r, g, b, false});
}

void MtaClientSession::onPacketPlayerList(NetBitStreamInterface& bitStream) {
    // Conforme bit-à-bit à Server/mods/deathmatch/logic/packets/CPlayerListPacket.cpp
    bool showInChat = false;
    if (!bitStream.ReadBit(showInChat)) return;

    while (bitStream.GetNumberOfUnreadBits() >= 48) {
        ElementID pid;
        unsigned char timeSyncCtx = 0;
        unsigned char nickLen = 0;
        if (!bitStream.Read(pid) || !bitStream.Read(timeSyncCtx) || !bitStream.Read(nickLen)) break;
        if (nickLen == 0 || nickLen > MAX_PLAYER_NICK_LENGTH) break;
        std::string nick(nickLen, '\0');
        if (!bitStream.Read(nick.data(), nickLen)) break;

        unsigned short playerBsVer = 0;
        unsigned int buildNum = 0;
        if (!bitStream.Read(playerBsVer) || !bitStream.Read(buildNum)) break;

        bool isDead = false, isSpawned = false, inVehicle = false, hasJetpack = false;
        bool nametagShowing = false, nametagColorOverridden = false, headless = false, frozen = false;
        if (!bitStream.ReadBit(isDead) || !bitStream.ReadBit(isSpawned) ||
            !bitStream.ReadBit(inVehicle) || !bitStream.ReadBit(hasJetpack) ||
            !bitStream.ReadBit(nametagShowing) || !bitStream.ReadBit(nametagColorOverridden) ||
            !bitStream.ReadBit(headless) || !bitStream.ReadBit(frozen)) {
            break;
        }

        unsigned char nametagLen = 0;
        if (!bitStream.Read(nametagLen)) break;
        if (nametagLen > 0) {
            std::string nt(nametagLen, '\0');
            if (!bitStream.Read(nt.data(), nametagLen)) break;
        }

        unsigned char ntR = 255, ntG = 255, ntB = 255;
        if (nametagColorOverridden) {
            if (!bitStream.Read(ntR) || !bitStream.Read(ntG) || !bitStream.Read(ntB)) break;
        }

        unsigned char moveAnim = 0;
        if (!bitStream.Read(moveAnim)) break;

        unsigned short model = 0;
        CVector pos(0.0f, 0.0f, 0.0f);
        float rotRad = 0.0f;
        ElementID occVehId = INVALID_ELEMENT_ID;
        unsigned char occSeat = 0;
        unsigned short dim = 0;
        unsigned char fightStyle = 0;
        SEntityAlphaSync alpha{};
        unsigned char interior = 0;

        if (isSpawned) {
            if (!bitStream.ReadCompressed(model)) break;
            bool hasTeam = false;
            if (!bitStream.ReadBit(hasTeam)) break;
            if (hasTeam) {
                ElementID teamId;
                if (!bitStream.Read(teamId)) break;
            }
            if (inVehicle) {
                SOccupiedSeatSync seat{};
                if (!bitStream.Read(occVehId) || !bitStream.Read(&seat)) break;
                occSeat = seat.data.ucSeat;
            } else {
                SPositionSync posSync(false);
                SPedRotationSync rotSync{};
                if (!bitStream.Read(&posSync) || !bitStream.Read(&rotSync)) break;
                pos = posSync.data.vecPosition;
                rotRad = rotSync.data.fRotation;
            }
            if (!bitStream.ReadCompressed(dim) || !bitStream.Read(fightStyle) ||
                !bitStream.Read(&alpha) || !bitStream.Read(interior)) {
                break;
            }
            for (unsigned char slot = 0; slot < 16; ++slot) {
                bool hasWep = false;
                if (!bitStream.ReadBit(hasWep)) return;
                if (hasWep) {
                    SWeaponTypeSync wt{};
                    if (!bitStream.Read(&wt)) return;
                }
            }
            bool animRunning = false;
            if (!bitStream.ReadBit(animRunning)) break;
            if (animRunning) {
                std::string blockName, animName;
                int animTime = 0;
                bool loop = false, updPos = false, interr = false, freezeLast = false, restoreTask = false;
                float blendTime = 0.0f, speed = 1.0f;
                double startTime = 0.0;
                if (!bitStream.ReadString(blockName) || !bitStream.ReadString(animName) ||
                    !bitStream.Read(animTime) || !bitStream.ReadBit(loop) ||
                    !bitStream.ReadBit(updPos) || !bitStream.ReadBit(interr) ||
                    !bitStream.ReadBit(freezeLast) || !bitStream.Read(blendTime) ||
                    !bitStream.ReadBit(restoreTask) || !bitStream.Read(startTime) ||
                    !bitStream.Read(speed)) {
                    break;
                }
            }
        }

        if (pid != m_localPlayerId && pid != INVALID_ELEMENT_ID) {
            CClientEntity* remote = m_elements.findById(pid);
            const bool isNew = (remote == nullptr);
            if (!remote) {
                remote = m_elements.createElement(pid, eClientEntityType::PLAYER, nick, m_elements.rootElement());
            }
            if (remote) {
                remote->SetName(nick);
                remote->SetSyncTimeContext(timeSyncCtx);
                remote->SetModel(model);
                remote->SetDimension(dim);
                remote->SetInterior(interior);
                remote->SetPrimaryColor(ntR, ntG, ntB);
                if (!inVehicle) {
                    remote->SetPosition(pos);
                    remote->SetRotation(CVector(0.0f, 0.0f, rotRad * kRadToDeg));
                    remote->RemoveElementData("_occupied_veh");
                } else {
                    remote->SetElementData("_occupied_veh", std::to_string(occVehId.Value()));
                    remote->SetElementData("_occupied_seat", std::to_string(occSeat));
                }
                if (isNew) {
                    m_luaManager.triggerEvent("onClientPlayerJoin", remote, {nick});
                    if (showInChat) {
                        appendChatLineLocked(ClientChatLine{"* " + nick + " has joined the game", 255, 100, 100, false});
                    }
                }
            }
        }
    }
}

void MtaClientSession::onPacketPlayerSpawn(NetBitStreamInterface& bitStream) {
    // Conforme bit-à-bit à Server/mods/deathmatch/logic/packets/CPlayerSpawnPacket.cpp
    ElementID playerId;
    unsigned char flags = 0;
    float x = 0.0f, y = 0.0f, z = 0.0f, rotDeg = 0.0f;
    unsigned short skin = 0;
    unsigned char interior = 0;
    unsigned short dimension = 0;
    ElementID teamId;
    unsigned char timeCtx = 0;

    if (!bitStream.Read(playerId) || !bitStream.Read(flags) ||
        !bitStream.Read(x) || !bitStream.Read(y) || !bitStream.Read(z) ||
        !bitStream.Read(rotDeg) || !bitStream.Read(skin) ||
        !bitStream.Read(interior) || !bitStream.Read(dimension) ||
        !bitStream.Read(teamId) || !bitStream.Read(timeCtx)) {
        return;
    }

    CClientEntity* ent = m_elements.findById(playerId);
    if (!ent && playerId != INVALID_ELEMENT_ID) {
        ent = (playerId == m_localPlayerId)
            ? m_elements.ensureLocalPlayer(playerId, m_nick)
            : m_elements.createElement(playerId, eClientEntityType::PLAYER, "", m_elements.rootElement());
    }
    if (ent) {
        ent->SetPosition(CVector(x, y, z));
        ent->SetRotation(CVector(0.0f, 0.0f, rotDeg));
        ent->SetModel(skin);
        ent->SetInterior(interior);
        ent->SetDimension(dimension);
        ent->SetHealth(100.0f);
        ent->SetSyncTimeContext(timeCtx);
    }

    if (playerId == m_localPlayerId) {
        m_localSyncTimeContext = timeCtx;
        m_pendingSpawn = PendingSpawnPoint{true, x, y, z, rotDeg, skin};
    }
    m_luaManager.triggerEvent("onClientPlayerSpawn", ent, {
        std::to_string(skin), std::to_string(x), std::to_string(y), std::to_string(z)
    });
}

void MtaClientSession::onPacketPlayerQuit(NetBitStreamInterface& bitStream) {
    ElementID pid;
    SQuitReasonSync reason{};
    if (!bitStream.Read(pid)) return;
    bitStream.Read(&reason);
    if (pid != m_localPlayerId && pid != INVALID_ELEMENT_ID) {
        if (CClientEntity* remote = m_elements.findById(pid)) {
            m_luaManager.triggerEvent("onClientPlayerQuit", remote, {std::to_string(reason.data.uiQuitReason)});
        }
        m_elements.destroyElement(pid);
    }
}

void MtaClientSession::onPacketPlayerPureSync(NetBitStreamInterface& bitStream) {
    // Conforme bit-à-bit à Server/mods/deathmatch/logic/packets/CPlayerPuresyncPacket.cpp::Write()
    ElementID playerId;
    unsigned char timeCtx = 0;
    unsigned short latency = 0;
    SFullKeysyncSync keys{};
    SPlayerPuresyncFlags flags{};

    if (!bitStream.Read(playerId) || !bitStream.Read(timeCtx) ||
        !bitStream.ReadCompressed(latency) || !bitStream.Read(&keys) ||
        !bitStream.Read(&flags)) {
        return;
    }

    ElementID contactId = INVALID_ELEMENT_ID;
    if (flags.data.bHasContact) {
        if (!bitStream.Read(contactId)) return;
    }

    SPositionSync position(false);
    SPedRotationSync rotation{};
    if (!bitStream.Read(&position) || !bitStream.Read(&rotation)) return;

    if (flags.data.bSyncingVelocity) {
        SVelocitySync vel{};
        if (!bitStream.Read(&vel)) return;
    }

    SPlayerHealthSync health{};
    SPlayerArmorSync armor{};
    SCameraRotationSync camRot{};
    if (!bitStream.Read(&health) || !bitStream.Read(&armor) || !bitStream.Read(&camRot)) {
        return;
    }

    if (playerId == INVALID_ELEMENT_ID || playerId == m_localPlayerId) {
        return;
    }

    CVector worldPos = position.data.vecPosition;
    if (flags.data.bHasContact && contactId != INVALID_ELEMENT_ID) {
        if (CClientEntity* contactEnt = m_elements.findById(contactId)) {
            worldPos += contactEnt->GetPosition();
        }
    }

    CClientEntity* remote = m_elements.findById(playerId);
    if (!remote) {
        remote = m_elements.createElement(playerId, eClientEntityType::PLAYER, "Player#" + std::to_string(playerId.Value()), m_elements.rootElement());
    }
    if (remote) {
        remote->SetSyncTimeContext(timeCtx);
        remote->SetPosition(worldPos);
        remote->SetRotation(CVector(0.0f, 0.0f, rotation.data.fRotation * kRadToDeg));
        remote->SetHealth(health.data.fValue);
        remote->SetArmor(armor.data.fValue);
        m_stats.pureSyncsReceived += 1;
    }
}

void MtaClientSession::onPacketVehiclePureSync(NetBitStreamInterface& bitStream) {
    // Conforme bit-à-bit à Server/mods/deathmatch/logic/packets/CVehiclePuresyncPacket.cpp::Write()
    ElementID driverId;
    unsigned char timeCtx = 0;
    unsigned short latency = 0;
    SFullKeysyncSync keys{};
    int remoteModel = 0;

    if (!bitStream.Read(driverId) || !bitStream.Read(timeCtx) ||
        !bitStream.ReadCompressed(latency) || !bitStream.Read(&keys) ||
        !bitStream.Read(remoteModel)) {
        return;
    }

    CClientEntity* driver = m_elements.findById(driverId);
    ElementID vehicleId = INVALID_ELEMENT_ID;
    unsigned int seat = 0;
    if (driver) {
        std::string vehStr, seatStr;
        if (driver->GetElementData("_occupied_veh", vehStr)) {
            vehicleId = static_cast<unsigned int>(std::strtoul(vehStr.c_str(), nullptr, 10));
        }
        if (driver->GetElementData("_occupied_seat", seatStr)) {
            seat = static_cast<unsigned int>(std::strtoul(seatStr.c_str(), nullptr, 10));
        }
    }

    if (seat == 0 && bitStream.GetNumberOfUnreadBits() >= 140) {
        SPositionSync pos(false);
        if (!bitStream.Read(&pos)) return;

        if (vehicleIsTrain(static_cast<uint16_t>(remoteModel))) {
            float trainPos = 0.0f, trainSpeed = 0.0f;
            bool trainDir = false;
            unsigned char trackId = 0;
            if (!bitStream.Read(trainPos) || !bitStream.ReadBit(trainDir) ||
                !bitStream.Read(trainSpeed) || !bitStream.Read(trackId)) {
                return;
            }
        }

        SRotationDegreesSync rot(false);
        SVelocitySync vel{};
        SVelocitySync turn{};
        SVehicleHealthSync hp{};
        if (!bitStream.Read(&rot) || !bitStream.Read(&vel) ||
            !bitStream.Read(&turn) || !bitStream.Read(&hp)) {
            return;
        }

        if (driver) {
            driver->SetPosition(pos.data.vecPosition);
            driver->SetSyncTimeContext(timeCtx);
        }
        if (CClientEntity* veh = m_elements.findById(vehicleId)) {
            veh->SetPosition(pos.data.vecPosition);
            veh->SetRotation(rot.data.vecRotation);
            veh->SetHealth(hp.data.fValue);
            if (remoteModel >= 400 && remoteModel <= 611) {
                veh->SetModel(static_cast<unsigned short>(remoteModel));
            }
        }
        m_stats.pureSyncsReceived += 1;
    }
}

void MtaClientSession::onPacketLuaEvent(NetBitStreamInterface& bitStream) {
    // Conforme bit-à-bit à Server/mods/deathmatch/logic/packets/CLuaEventPacket.cpp
    unsigned short nameLen = 0;
    if (!bitStream.ReadCompressed(nameLen) || nameLen == 0 || nameLen >= (MAX_EVENT_NAME_LENGTH - 1)) {
        return;
    }
    std::string eventName;
    if (!bitStream.ReadStringCharacters(eventName, nameLen)) return;

    ElementID sourceId;
    if (!bitStream.Read(sourceId)) return;

    std::vector<std::string> args;
    if (!readLuaArguments(bitStream, args)) return;

    m_stats.luaEventsReceived += 1;
    m_recentLuaEvents.push_back(ReceivedLuaEventRecord{eventName, sourceId, args});
    if (m_recentLuaEvents.size() > 32) {
        m_recentLuaEvents.erase(m_recentLuaEvents.begin());
    }

    CClientEntity* src = (sourceId != INVALID_ELEMENT_ID) ? m_elements.findById(sourceId) : m_elements.rootElement();
    m_luaManager.triggerEvent(eventName, src ? src : m_elements.rootElement(), args);
}

void MtaClientSession::onPacketResourceStart(NetBitStreamInterface& bitStream) {
    // Conforme bit-à-bit à Server/mods/deathmatch/logic/packets/CResourceStartPacket.cpp:50-90
    unsigned char nameLen = 0;
    if (!bitStream.Read(nameLen) || nameLen == 0) return;
    std::string resName(nameLen, '\0');
    if (!bitStream.Read(resName.data(), nameLen)) return;

    ClientResourceRecord rec{};
    rec.name = resName;
    unsigned short noClientCacheCount = 0;
    if (!bitStream.Read(rec.startCounter) ||
        !bitStream.Read(rec.netId) ||
        !bitStream.Read(rec.rootElementId) ||
        !bitStream.Read(rec.dynamicElementRootId) ||
        !bitStream.Read(noClientCacheCount) ||
        !bitStream.ReadString(rec.minServerVersion) ||
        !bitStream.ReadString(rec.minClientVersion) ||
        !bitStream.ReadBit(rec.oopEnabled) ||
        !bitStream.Read(rec.downloadPriorityGroup)) {
        return;
    }

    m_resourceManager.registerRemoteResource(rec);
    m_stats.resourcesStarted += 1;
}

void MtaClientSession::onPacketResourceStop(NetBitStreamInterface& bitStream) {
    unsigned short netId = 0;
    if (!bitStream.Read(netId)) return;
    m_resourceManager.stopResourceByNetId(netId);
}

void MtaClientSession::onPacketEntityAdd(NetBitStreamInterface& bitStream) {
    // Conforme bit-à-bit à Server/mods/deathmatch/logic/packets/CEntityAddPacket.cpp
    unsigned int numEntities = 0;
    if (!bitStream.ReadCompressed(numEntities)) return;

    for (unsigned int i = 0; i < numEntities; ++i) {
        ElementID entityId;
        unsigned char typeId = 0;
        ElementID parentId;
        unsigned char interior = 0;
        unsigned short dimension = 0;

        if (!bitStream.Read(entityId) || !bitStream.Read(typeId) ||
            !bitStream.Read(parentId) || !bitStream.Read(interior) ||
            !bitStream.ReadCompressed(dimension)) {
            break;
        }

        bool isAttached = false;
        if (!bitStream.ReadBit(isAttached)) break;
        if (isAttached) {
            ElementID attachedToId;
            SPositionSync attPos(false);
            SRotationDegreesSync attRot(false);
            if (!bitStream.Read(attachedToId) || !bitStream.Read(&attPos) || !bitStream.Read(&attRot)) break;
        }

        bool collisionsEnabled = true;
        bool callPropagation = true;
        if (!bitStream.ReadBit(collisionsEnabled) || !bitStream.ReadBit(callPropagation)) break;

        // Custom synced element data (CCustomData::CountOnlySynchronized() retourne unsigned short !)
        unsigned short numCustomData = 0;
        if (!bitStream.ReadCompressed(numCustomData)) break;
        std::vector<std::pair<std::string, std::string>> customData;
        customData.reserve(std::min<unsigned short>(numCustomData, static_cast<unsigned short>(64u)));
        bool customDataOk = true;
        for (unsigned short c = 0; c < numCustomData; ++c) {
            unsigned char keyLen = 0;
            if (!bitStream.Read(keyLen)) { customDataOk = false; break; }
            std::string key(keyLen, '\0');
            if (keyLen > 0 && !bitStream.Read(key.data(), keyLen)) { customDataOk = false; break; }
            std::string val;
            if (!readLuaArgument(bitStream, val)) { customDataOk = false; break; }
            customData.emplace_back(std::move(key), std::move(val));
        }
        if (!customDataOk) break;

        unsigned short nameLen = 0;
        if (!bitStream.ReadCompressed(nameLen)) break;
        std::string name;
        if (nameLen > 0) {
            if (!bitStream.CanReadNumberOfBytes(nameLen)) break;
            name.resize(nameLen);
            if (!bitStream.Read(name.data(), nameLen)) break;
        }

        unsigned char syncTimeCtx = 0;
        if (!bitStream.Read(syncTimeCtx)) break;

        CClientEntity* parent = (parentId != INVALID_ELEMENT_ID) ? m_elements.findById(parentId) : m_elements.rootElement();
        if (!parent) parent = m_elements.rootElement();

        auto ensureEntity = [&](eClientEntityType et) -> CClientEntity* {
            CClientEntity* e = m_elements.findById(entityId);
            if (!e && entityId != INVALID_ELEMENT_ID) {
                e = m_elements.createElement(entityId, et, name, parent);
            }
            if (e) {
                if (!name.empty()) e->SetName(name);
                e->SetInterior(interior);
                e->SetDimension(dimension);
                e->SetSyncTimeContext(syncTimeCtx);
                for (const auto& kv : customData) {
                    e->SetElementData(kv.first, kv.second);
                }
            }
            return e;
        };

        bool parsedBody = true;
        switch (typeId) {
            case 2: {  // CElement::VEHICLE
                SPositionSync pos(false);
                SRotationDegreesSync rot(false);
                uint16_t model = 0;
                SVehicleHealthSync hp{};
                unsigned char blowState = 0;
                unsigned char numColorsMinus1 = 0;

                if (!bitStream.Read(&pos) || !bitStream.Read(&rot) ||
                    !bitStream.Read(model) || !bitStream.Read(&hp) ||
                    !bitStream.ReadBits(reinterpret_cast<char*>(&blowState), 2) ||
                    !bitStream.ReadBits(reinterpret_cast<char*>(&numColorsMinus1), 2)) {
                    parsedBody = false;
                    break;
                }

                unsigned char primaryR = 230, primaryG = 230, primaryB = 235;
                for (unsigned int ci = 0; ci <= static_cast<unsigned int>(numColorsMinus1 & 3u); ++ci) {
                    unsigned char r = 255, g = 255, b = 255;
                    if (!bitStream.Read(r) || !bitStream.Read(g) || !bitStream.Read(b)) {
                        parsedBody = false;
                        break;
                    }
                    if (ci == 0) {
                        primaryR = r; primaryG = g; primaryB = b;
                    }
                }
                if (!parsedBody) break;

                SPaintjobSync paintjob{};
                SVehicleDamageSync damage(true, true, true, true, false);
                unsigned char var1 = 255, var2 = 255;
                if (!bitStream.Read(&paintjob) || !bitStream.Read(&damage) ||
                    !bitStream.Read(var1) || !bitStream.Read(var2)) {
                    parsedBody = false;
                    break;
                }

                if (vehicleHasTurret(model)) {
                    SVehicleTurretSync turret{};
                    if (!bitStream.Read(&turret)) { parsedBody = false; break; }
                }
                if (vehicleHasAdjustableProperty(model)) {
                    unsigned short adj = 0;
                    if (!bitStream.ReadCompressed(adj)) { parsedBody = false; break; }
                }
                if (vehicleHasDoors(model)) {
                    SDoorOpenRatioSync door{};
                    for (int d = 0; d < 6; ++d) {
                        if (!bitStream.Read(&door)) { parsedBody = false; break; }
                    }
                    if (!parsedBody) break;
                }

                unsigned char numUpgrades = 0;
                if (!bitStream.Read(numUpgrades)) { parsedBody = false; break; }
                for (unsigned char u = 0; u < numUpgrades; ++u) {
                    unsigned char upg = 0;
                    if (!bitStream.Read(upg)) { parsedBody = false; break; }
                }
                if (!parsedBody) break;

                char regPlate[8]{};
                SOverrideLightsSync overrideLights{};
                if (!bitStream.Read(regPlate, 8) || !bitStream.Read(&overrideLights)) {
                    parsedBody = false;
                    break;
                }

                // 12 drapeaux booléens véhicule
                bool vehFlags[12]{};
                for (int f = 0; f < 12; ++f) {
                    if (!bitStream.ReadBit(vehFlags[f])) { parsedBody = false; break; }
                }
                if (!parsedBody) break;

                SEntityAlphaSync alpha{};
                bool hasHeadlightColor = false;
                if (!bitStream.Read(&alpha) || !bitStream.ReadBit(hasHeadlightColor)) {
                    parsedBody = false;
                    break;
                }
                if (hasHeadlightColor) {
                    unsigned char hr = 0, hg = 0, hb = 0;
                    if (!bitStream.Read(hr) || !bitStream.Read(hg) || !bitStream.Read(hb)) {
                        parsedBody = false;
                        break;
                    }
                }

                bool hasHandling = false;
                if (!bitStream.ReadBit(hasHandling)) { parsedBody = false; break; }
                if (hasHandling) {
                    SVehicleHandlingSync handling{};
                    if (!bitStream.Read(&handling)) { parsedBody = false; break; }
                }

                bool hasSirens = false;
                if (!bitStream.ReadBit(hasSirens)) { parsedBody = false; break; }
                if (hasSirens) {
                    unsigned char sirenCount = 0, sirenType = 0;
                    if (!bitStream.Read(sirenCount) || !bitStream.Read(sirenType)) { parsedBody = false; break; }
                    for (unsigned char s = 0; s < sirenCount; ++s) {
                        SVehicleSirenSync siren{};
                        if (!bitStream.Read(&siren)) { parsedBody = false; break; }
                    }
                    if (!parsedBody) break;
                }

                if (CClientEntity* veh = ensureEntity(eClientEntityType::VEHICLE)) {
                    veh->SetPosition(pos.data.vecPosition);
                    veh->SetRotation(rot.data.vecRotation);
                    veh->SetModel(model);
                    veh->SetHealth(hp.data.fValue);
                    veh->SetPrimaryColor(primaryR, primaryG, primaryB);
                    veh->SetElementData("locked", vehFlags[4] ? "1" : "0");
                    veh->SetElementData("engine", vehFlags[3] ? "1" : "0");
                }
                m_stats.entitiesAdded += 1;
                break;
            }

            case 3:   // CElement::OBJECT
            case 18: { // CElement::WEAPON
                SPositionSync pos(false);
                SRotationRadiansSync rotRad(false);
                unsigned short model = 0;
                SEntityAlphaSync alpha{};
                bool isLowLod = false;
                ElementID lowLodId;
                bool dblSided = false, breakable = false, visAllDim = false, moving = false;

                if (!bitStream.Read(&pos) || !bitStream.Read(&rotRad) ||
                    !bitStream.ReadCompressed(model) || !bitStream.Read(&alpha) ||
                    !bitStream.ReadBit(isLowLod) || !bitStream.Read(lowLodId) ||
                    !bitStream.ReadBit(dblSided) || !bitStream.ReadBit(breakable) ||
                    !bitStream.ReadBit(visAllDim) || !bitStream.ReadBit(moving)) {
                    parsedBody = false;
                    break;
                }
                if (moving) {
                    // CPositionRotationAnimation : interrompt proprement ce paquet si actif
                    parsedBody = false;
                    break;
                }

                bool isUniform = true;
                if (!bitStream.ReadBit(isUniform)) { parsedBody = false; break; }
                if (isUniform) {
                    bool isUnit = true;
                    if (!bitStream.ReadBit(isUnit)) { parsedBody = false; break; }
                    if (!isUnit) {
                        float sc = 1.0f;
                        if (!bitStream.Read(sc)) { parsedBody = false; break; }
                    }
                } else {
                    float sx = 1.0f, sy = 1.0f, sz = 1.0f;
                    if (!bitStream.Read(sx) || !bitStream.Read(sy) || !bitStream.Read(sz)) {
                        parsedBody = false;
                        break;
                    }
                }

                bool frozen = false, broken = false, respawnable = false;
                SObjectHealthSync hp{};
                if (!bitStream.ReadBit(frozen) || !bitStream.Read(&hp) ||
                    !bitStream.ReadBit(broken) || !bitStream.ReadBit(respawnable)) {
                    parsedBody = false;
                    break;
                }

                if (typeId == 18) {
                    unsigned char targetType = 0;
                    if (!bitStream.ReadBits(reinterpret_cast<char*>(&targetType), 3)) { parsedBody = false; break; }
                    if (targetType == 1) {  // TARGET_TYPE_ENTITY
                        ElementID targetId;
                        if (!bitStream.Read(targetId)) { parsedBody = false; break; }
                        // Subtarget dépend du type de cible ; arrêt propre pour ne pas désaligner
                        parsedBody = false;
                        break;
                    } else if (targetType == 2) {  // TARGET_TYPE_VECTOR
                        float tx = 0.0f, ty = 0.0f, tz = 0.0f;
                        if (!bitStream.ReadVector(tx, ty, tz)) { parsedBody = false; break; }
                    }
                    bool changed = false;
                    if (!bitStream.ReadBit(changed)) { parsedBody = false; break; }
                    if (changed) {
                        unsigned short dmg = 0;
                        float acc = 0.0f, tr = 0.0f, wr = 0.0f;
                        if (!bitStream.ReadBits(reinterpret_cast<char*>(&dmg), 12) ||
                            !bitStream.Read(acc) || !bitStream.Read(tr) || !bitStream.Read(wr)) {
                            parsedBody = false;
                            break;
                        }
                    }
                    for (int b = 0; b < 13; ++b) {
                        bool cfg = false;
                        if (!bitStream.ReadBit(cfg)) { parsedBody = false; break; }
                    }
                    unsigned char wState = 0;
                    unsigned short wAmmo = 0, wClip = 0;
                    ElementID wOwner;
                    if (!parsedBody || !bitStream.ReadBits(reinterpret_cast<char*>(&wState), 4) ||
                        !bitStream.Read(wAmmo) || !bitStream.Read(wClip) || !bitStream.Read(wOwner)) {
                        parsedBody = false;
                        break;
                    }
                }

                if (CClientEntity* obj = ensureEntity(typeId == 18 ? eClientEntityType::WEAPON : eClientEntityType::OBJECT)) {
                    obj->SetPosition(pos.data.vecPosition);
                    obj->SetRotation(CVector(
                        rotRad.data.vecRotation.fX * kRadToDeg,
                        rotRad.data.vecRotation.fY * kRadToDeg,
                        rotRad.data.vecRotation.fZ * kRadToDeg));
                    obj->SetModel(model);
                    obj->SetHealth(hp.data.fValue);
                }
                m_stats.entitiesAdded += 1;
                break;
            }

            case 0: {  // CElement::DUMMY
                unsigned short typeNameLen = 0;
                if (!bitStream.ReadCompressed(typeNameLen)) { parsedBody = false; break; }
                std::string dummyType;
                if (typeNameLen > 0) {
                    if (!bitStream.CanReadNumberOfBytes(typeNameLen)) { parsedBody = false; break; }
                    dummyType.resize(typeNameLen);
                    if (!bitStream.Read(dummyType.data(), typeNameLen)) { parsedBody = false; break; }
                }
                bool hasPos = false;
                if (!bitStream.ReadBit(hasPos)) { parsedBody = false; break; }
                SPositionSync pos(false);
                if (hasPos && !bitStream.Read(&pos)) { parsedBody = false; break; }

                if (CClientEntity* dummy = ensureEntity(eClientEntityType::DUMMY)) {
                    if (hasPos) dummy->SetPosition(pos.data.vecPosition);
                    if (!dummyType.empty()) dummy->SetElementData("_dummy_type", dummyType);
                }
                m_stats.entitiesAdded += 1;
                break;
            }

            case 1:   // CElement::PLAYER
            case 16: { // CElement::SCRIPTFILE
                if (typeId == 1 && entityId != m_localPlayerId) {
                    ensureEntity(eClientEntityType::PLAYER);
                }
                m_stats.entitiesAdded += 1;
                break;
            }

            case 4: {  // CElement::MARKER
                SPositionSync pos(false);
                SMarkerTypeSync mType{};
                float mSize = 1.0f;
                SColorSync mCol{};
                if (!bitStream.Read(&pos) || !bitStream.Read(&mType) ||
                    !bitStream.Read(mSize) || !bitStream.Read(&mCol)) {
                    parsedBody = false;
                    break;
                }
                if (mType.data.ucType == 0 || mType.data.ucType == 1) {
                    bool hasTarget = false;
                    if (!bitStream.ReadBit(hasTarget)) { parsedBody = false; break; }
                    if (hasTarget) {
                        SPositionSync targetPos(false);
                        if (!bitStream.Read(&targetPos)) { parsedBody = false; break; }
                        if (mType.data.ucType == 0) {
                            unsigned char ar = 0, ag = 0, ab = 0, aa = 0;
                            float aSize = 0.0f;
                            if (!bitStream.Read(ar) || !bitStream.Read(ag) ||
                                !bitStream.Read(ab) || !bitStream.Read(aa) || !bitStream.Read(aSize)) {
                                parsedBody = false;
                                break;
                            }
                        }
                    }
                }
                bool ignAlpha = false;
                if (!bitStream.ReadBit(ignAlpha)) { parsedBody = false; break; }
                if (CClientEntity* mk = ensureEntity(eClientEntityType::MARKER)) {
                    mk->SetPosition(pos.data.vecPosition);
                    mk->SetPrimaryColor(mCol.data.ucR, mCol.data.ucG, mCol.data.ucB);
                }
                m_stats.entitiesAdded += 1;
                break;
            }

            case 5: {  // CElement::BLIP
                SPositionSync pos(false);
                short ordering = 0;
                SIntegerSync<unsigned short, 14> visDist;
                SIntegerSync<unsigned char, 6> icon;
                SIntegerSync<unsigned char, 5> size;
                SColorSync col{};
                if (!bitStream.Read(&pos) || !bitStream.ReadCompressed(ordering) ||
                    !bitStream.Read(&visDist) || !bitStream.Read(&icon) ||
                    !bitStream.Read(&size) || !bitStream.Read(&col)) {
                    parsedBody = false;
                    break;
                }
                if (CClientEntity* bl = ensureEntity(eClientEntityType::BLIP)) {
                    bl->SetPosition(pos.data.vecPosition);
                    bl->SetPrimaryColor(col.data.ucR, col.data.ucG, col.data.ucB);
                }
                m_stats.entitiesAdded += 1;
                break;
            }

            case 6: {  // CElement::PICKUP
                SPositionSync pos(false);
                unsigned short model = 0;
                bool visible = true;
                SPickupTypeSync pType{};
                if (!bitStream.Read(&pos) || !bitStream.ReadCompressed(model) ||
                    !bitStream.ReadBit(visible) || !bitStream.Read(&pType)) {
                    parsedBody = false;
                    break;
                }
                if (pType.data.ucType == 0) {
                    SPlayerHealthSync hp{};
                    if (!bitStream.Read(&hp)) { parsedBody = false; break; }
                } else if (pType.data.ucType == 1) {
                    SPlayerArmorSync ar{};
                    if (!bitStream.Read(&ar)) { parsedBody = false; break; }
                } else if (pType.data.ucType == 2) {
                    SWeaponTypeSync wt{};
                    if (!bitStream.Read(&wt)) { parsedBody = false; break; }
                    SWeaponAmmoSync ammo(wt.data.ucWeaponType, true, false);
                    if (!bitStream.Read(&ammo)) { parsedBody = false; break; }
                }
                if (CClientEntity* pk = ensureEntity(eClientEntityType::PICKUP)) {
                    pk->SetPosition(pos.data.vecPosition);
                    pk->SetModel(model);
                }
                m_stats.entitiesAdded += 1;
                break;
            }

            case 7: {  // CElement::RADAR_AREA
                SPosition2DSync pos2d(false), size2d(false);
                unsigned char r = 0, g = 0, b = 0, a = 0;
                bool flashing = false;
                if (!bitStream.Read(&pos2d) || !bitStream.Read(&size2d) ||
                    !bitStream.Read(r) || !bitStream.Read(g) || !bitStream.Read(b) || !bitStream.Read(a) ||
                    !bitStream.ReadBit(flashing)) {
                    parsedBody = false;
                    break;
                }
                ensureEntity(eClientEntityType::RADAR_AREA);
                m_stats.entitiesAdded += 1;
                break;
            }

            case 13: {  // CElement::TEAM
                unsigned short tLen = 0;
                if (!bitStream.ReadCompressed(tLen)) { parsedBody = false; break; }
                std::string tName(tLen, '\0');
                if (tLen > 0 && !bitStream.Read(tName.data(), tLen)) { parsedBody = false; break; }
                unsigned char tr = 255, tg = 255, tb = 255;
                bool ff = false;
                unsigned int numPl = 0;
                if (!bitStream.Read(tr) || !bitStream.Read(tg) || !bitStream.Read(tb) ||
                    !bitStream.ReadBit(ff) || !bitStream.Read(numPl)) {
                    parsedBody = false;
                    break;
                }
                for (unsigned int p = 0; p < numPl; ++p) {
                    ElementID pid;
                    if (!bitStream.Read(pid)) { parsedBody = false; break; }
                }
                if (!parsedBody) break;
                if (CClientEntity* tm = ensureEntity(eClientEntityType::TEAM)) {
                    tm->SetName(tName);
                    tm->SetPrimaryColor(tr, tg, tb);
                }
                m_stats.entitiesAdded += 1;
                break;
            }

            case 14: {  // CElement::PED
                SPositionSync pos(false);
                unsigned short model = 0;
                SPedRotationSync pedRot{};
                SPlayerHealthSync hp{};
                SPlayerArmorSync ar{};
                unsigned short numStats = 0;
                if (!bitStream.Read(&pos) || !bitStream.ReadCompressed(model) ||
                    !bitStream.Read(&pedRot) || !bitStream.Read(&hp) ||
                    !bitStream.Read(&ar) || !bitStream.ReadCompressed(numStats)) {
                    parsedBody = false;
                    break;
                }
                for (unsigned short s = 0; s < numStats; ++s) {
                    unsigned short statId = 0;
                    SPedStatSync st{};
                    if (!bitStream.ReadBits(reinterpret_cast<char*>(&statId), 9) || !bitStream.Read(&st)) {
                        parsedBody = false;
                        break;
                    }
                }
                if (!parsedBody) break;
                bool inVeh = false;
                if (!bitStream.ReadBit(inVeh)) { parsedBody = false; break; }
                if (inVeh) {
                    ElementID vid;
                    SOccupiedSeatSync seat{};
                    if (!bitStream.Read(vid) || !bitStream.Read(&seat)) { parsedBody = false; break; }
                }
                bool f1 = false, f2 = false, f3 = false, f4 = false;
                SEntityAlphaSync alpha{};
                unsigned char moveAnim = 0;
                unsigned char numClothes = 0;
                if (!bitStream.ReadBit(f1) || !bitStream.ReadBit(f2) ||
                    !bitStream.ReadBit(f3) || !bitStream.ReadBit(f4) ||
                    !bitStream.Read(&alpha) || !bitStream.Read(moveAnim) ||
                    !bitStream.Read(numClothes)) {
                    parsedBody = false;
                    break;
                }
                for (unsigned char c = 0; c < numClothes; ++c) {
                    unsigned char texL = 0, modL = 0, cType = 0;
                    if (!bitStream.Read(texL)) { parsedBody = false; break; }
                    if (texL > 0) { std::string t(texL, '\0'); if (!bitStream.Read(t.data(), texL)) { parsedBody = false; break; } }
                    if (!bitStream.Read(modL)) { parsedBody = false; break; }
                    if (modL > 0) { std::string m(modL, '\0'); if (!bitStream.Read(m.data(), modL)) { parsedBody = false; break; } }
                    if (!bitStream.Read(cType)) { parsedBody = false; break; }
                }
                if (!parsedBody) break;
                while (true) {
                    unsigned char slot = 0xFF;
                    if (!bitStream.Read(slot)) { parsedBody = false; break; }
                    if (slot == 0xFF) break;
                    unsigned char wt = 0;
                    unsigned short wa = 0;
                    if (!bitStream.Read(wt) || !bitStream.Read(wa)) { parsedBody = false; break; }
                }
                if (!parsedBody) break;
                unsigned char curWepSlot = 0;
                bool animRunning = false;
                if (!bitStream.Read(curWepSlot) || !bitStream.ReadBit(animRunning)) { parsedBody = false; break; }
                if (animRunning) {
                    std::string bn, an;
                    int tm = 0;
                    bool b1 = false, b2 = false, b3 = false, b4 = false, b5 = false;
                    float bt = 0.0f, et = 0.0f, sp = 1.0f;
                    if (!bitStream.ReadString(bn) || !bitStream.ReadString(an) ||
                        !bitStream.Read(tm) || !bitStream.ReadBit(b1) || !bitStream.ReadBit(b2) ||
                        !bitStream.ReadBit(b3) || !bitStream.ReadBit(b4) || !bitStream.Read(bt) ||
                        !bitStream.ReadBit(b5) || !bitStream.Read(et) || !bitStream.Read(sp)) {
                        parsedBody = false;
                        break;
                    }
                }
                if (CClientEntity* ped = ensureEntity(eClientEntityType::PED)) {
                    ped->SetPosition(pos.data.vecPosition);
                    ped->SetRotation(CVector(0.0f, 0.0f, pedRot.data.fRotation * kRadToDeg));
                    ped->SetModel(model);
                    ped->SetHealth(hp.data.fValue);
                    ped->SetArmor(ar.data.fValue);
                }
                m_stats.entitiesAdded += 1;
                break;
            }

            case 15: {  // CElement::COLSHAPE
                SColshapeTypeSync csType{};
                SPositionSync pos(false);
                bool enabled = true, autoCall = false;
                if (!bitStream.Read(&csType) || !bitStream.Read(&pos) ||
                    !bitStream.ReadBit(enabled) || !bitStream.ReadBit(autoCall)) {
                    parsedBody = false;
                    break;
                }
                switch (csType.data.ucType) {
                    case 0: case 2: { float r = 0.0f; parsedBody = bitStream.Read(r); break; }
                    case 1: { SPositionSync sz(false); parsedBody = bitStream.Read(&sz); break; }
                    case 3: { SPosition2DSync sz(false); parsedBody = bitStream.Read(&sz); break; }
                    case 5: { float r = 0.0f, h = 0.0f; parsedBody = bitStream.Read(r) && bitStream.Read(h); break; }
                    case 4: {
                        unsigned int pts = 0;
                        if (!bitStream.ReadCompressed(pts)) { parsedBody = false; break; }
                        for (unsigned int p = 0; p < pts; ++p) {
                            SPosition2DSync v(false);
                            if (!bitStream.Read(&v)) { parsedBody = false; break; }
                        }
                        float fl = 0.0f, cl = 0.0f;
                        if (parsedBody) parsedBody = bitStream.Read(fl) && bitStream.Read(cl);
                        break;
                    }
                    default: parsedBody = false; break;
                }
                if (parsedBody) {
                    if (CClientEntity* cs = ensureEntity(eClientEntityType::COLSHAPE)) {
                        cs->SetPosition(pos.data.vecPosition);
                    }
                    m_stats.entitiesAdded += 1;
                }
                break;
            }

            case 17: {  // CElement::WATER
                unsigned char numVerts = 0;
                if (!bitStream.Read(numVerts)) { parsedBody = false; break; }
                for (unsigned char v = 0; v < numVerts; ++v) {
                    short vx = 0, vy = 0;
                    float vz = 0.0f;
                    if (!bitStream.Read(vx) || !bitStream.Read(vy) || !bitStream.Read(vz)) {
                        parsedBody = false;
                        break;
                    }
                }
                bool shallow = false;
                if (parsedBody) parsedBody = bitStream.ReadBit(shallow);
                if (parsedBody) m_stats.entitiesAdded += 1;
                break;
            }

            case 23: {  // CElement::BUILDING
                SPositionSync pos(false);
                SRotationRadiansSync rotRad(false);
                unsigned short model = 0;
                ElementID lowLodId;
                if (!bitStream.Read(&pos) || !bitStream.Read(&rotRad) ||
                    !bitStream.ReadCompressed(model) || !bitStream.Read(lowLodId)) {
                    parsedBody = false;
                    break;
                }
                if (CClientEntity* bld = ensureEntity(eClientEntityType::BUILDING)) {
                    bld->SetPosition(pos.data.vecPosition);
                    bld->SetRotation(CVector(
                        rotRad.data.vecRotation.fX * kRadToDeg,
                        rotRad.data.vecRotation.fY * kRadToDeg,
                        rotRad.data.vecRotation.fZ * kRadToDeg));
                    bld->SetModel(model);
                }
                m_stats.entitiesAdded += 1;
                break;
            }

            default:
                parsedBody = false;
                break;
        }

        if (!parsedBody) {
            break;
        }
    }
}

void MtaClientSession::onPacketEntityRemove(NetBitStreamInterface& bitStream) {
    // Conforme bit-à-bit à Server/mods/deathmatch/logic/packets/CEntityRemovePacket.cpp
    while (bitStream.GetNumberOfUnreadBits() >= 17) {
        ElementID eid;
        if (!bitStream.Read(eid)) break;
        if (eid != INVALID_ELEMENT_ID && eid != m_localPlayerId && eid != m_rootElementId) {
            if (m_elements.destroyElement(eid)) {
                m_stats.entitiesRemoved += 1;
            }
        }
    }
}

void MtaClientSession::appendChatLineLocked(const ClientChatLine& line) {
    m_chatLog.push_back(line);
    if (m_chatLog.size() > 64) {
        m_chatLog.erase(m_chatLog.begin());
    }
}

MtaSessionStatus MtaClientSession::status() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_status;
}

std::string MtaClientSession::serverHost() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_host;
}

unsigned short MtaClientSession::serverPort() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_port;
}

std::string MtaClientSession::serverName() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_serverName;
}

std::string MtaClientSession::serverVersionText() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_serverVersionText;
}

std::string MtaClientSession::serverVersionSortable() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_serverVersionSortable;
}

std::string MtaClientSession::localNick() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_nick;
}

ElementID MtaClientSession::localPlayerId() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_localPlayerId;
}

ElementID MtaClientSession::rootElementId() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_rootElementId;
}

unsigned char MtaClientSession::localSyncTimeContext() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_localSyncTimeContext;
}

std::string MtaClientSession::disconnectReason() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_disconnectReason;
}

std::vector<ClientChatLine> MtaClientSession::chatLog() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_chatLog;
}

std::vector<ReceivedLuaEventRecord> MtaClientSession::recentLuaEvents() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_recentLuaEvents;
}

std::vector<SyncedWorldEntity> MtaClientSession::syncedWorldEntities() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    std::vector<SyncedWorldEntity> out;
    const eClientEntityType types[] = {
        eClientEntityType::VEHICLE,
        eClientEntityType::PLAYER,
        eClientEntityType::PED,
        eClientEntityType::OBJECT,
        eClientEntityType::BUILDING
    };
    for (eClientEntityType t : types) {
        const auto list = m_elements.findByType(t);
        for (const CClientEntity* e : list) {
            if (!e) continue;
            SyncedWorldEntity s{};
            s.elementId = e->GetID().Value();
            s.type = e->GetType();
            s.modelId = e->GetModel();
            s.name = e->GetName();
            const CVector& p = e->GetPosition();
            const CVector& r = e->GetRotation();
            s.x = p.fX; s.y = p.fY; s.z = p.fZ;
            s.rotX = r.fX; s.rotY = r.fY; s.rotZ = r.fZ;
            s.health = e->GetHealth();
            s.colorR = e->GetColorR();
            s.colorG = e->GetColorG();
            s.colorB = e->GetColorB();
            s.isLocalPlayer = (e->GetID() == m_localPlayerId);
            out.push_back(std::move(s));
        }
    }
    return out;
}

PendingSpawnPoint MtaClientSession::consumePendingSpawnPoint() {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    PendingSpawnPoint p = m_pendingSpawn;
    m_pendingSpawn.valid = false;
    return p;
}

MtaSessionStats MtaClientSession::stats() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_stats;
}

std::string MtaClientSession::buildSessionSnapshotJson() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    std::ostringstream os;
    os << std::fixed << std::setprecision(2)
       << "{"
       << "\"status\":\"" << MtaSessionStatusToString(m_status) << "\","
       << "\"host\":\"" << escapeJson(m_host) << "\","
       << "\"port\":" << m_port << ","
       << "\"nick\":\"" << escapeJson(m_nick) << "\","
       << "\"mod_name\":\"" << escapeJson(m_modName) << "\","
       << "\"server_name\":\"" << escapeJson(m_serverName) << "\","
       << "\"server_version\":\"" << escapeJson(m_serverVersionText) << "\","
       << "\"local_player_id\":" << m_localPlayerId.Value() << ","
       << "\"root_element_id\":" << m_rootElementId.Value() << ","
       << "\"sync_time_context\":" << static_cast<int>(m_localSyncTimeContext) << ","
       << "\"disconnect_reason\":\"" << escapeJson(m_disconnectReason) << "\","
       << "\"packets_received\":" << m_stats.packetsReceived << ","
       << "\"packets_sent\":" << m_stats.packetsSent << ","
       << "\"entities_added\":" << m_stats.entitiesAdded << ","
       << "\"entities_removed\":" << m_stats.entitiesRemoved << ","
       << "\"lua_events_received\":" << m_stats.luaEventsReceived << ","
       << "\"lua_events_sent\":" << m_stats.luaEventsSent << ","
       << "\"puresyncs_sent\":" << m_stats.pureSyncsSent << ","
       << "\"puresyncs_received\":" << m_stats.pureSyncsReceived << ","
       << "\"elements_count\":" << m_elements.count() << ","
       << "\"resources\":[";
    const auto& resources = m_resourceManager.resources();
    for (std::size_t i = 0; i < resources.size(); ++i) {
        if (i > 0) os << ",";
        os << "{\"name\":\"" << escapeJson(resources[i].name)
           << "\",\"net_id\":" << resources[i].netId
           << ",\"root_id\":" << resources[i].rootElementId.Value() << "}";
    }
    os << "],\"entities\":[";
    const auto entities = syncedWorldEntities();
    bool firstEnt = true;
    for (const auto& e : entities) {
        if (e.isLocalPlayer) continue;
        if (!firstEnt) os << ",";
        firstEnt = false;
        os << "{\"id\":" << e.elementId
           << ",\"type\":\"" << ClientEntityTypeToString(e.type) << "\""
           << ",\"model\":" << e.modelId
           << ",\"name\":\"" << escapeJson(e.name) << "\""
           << ",\"x\":" << e.x << ",\"y\":" << e.y << ",\"z\":" << e.z
           << ",\"rz\":" << e.rotZ
           << ",\"hp\":" << e.health
           << ",\"r\":" << static_cast<int>(e.colorR)
           << ",\"g\":" << static_cast<int>(e.colorG)
           << ",\"b\":" << static_cast<int>(e.colorB) << "}";
    }
    os << "],\"lua_events\":[";
    for (std::size_t i = 0; i < m_recentLuaEvents.size(); ++i) {
        if (i > 0) os << ",";
        os << "{\"name\":\"" << escapeJson(m_recentLuaEvents[i].eventName)
           << "\",\"source_id\":" << m_recentLuaEvents[i].sourceId.Value()
           << ",\"args\":[";
        for (std::size_t a = 0; a < m_recentLuaEvents[i].args.size(); ++a) {
            if (a > 0) os << ",";
            os << "\"" << escapeJson(m_recentLuaEvents[i].args[a]) << "\"";
        }
        os << "]}";
    }
    os << "],\"chat\":[";
    for (std::size_t i = 0; i < m_chatLog.size(); ++i) {
        if (i > 0) os << ",";
        os << "{\"text\":\"" << escapeJson(m_chatLog[i].text)
           << "\",\"r\":" << static_cast<int>(m_chatLog[i].r)
           << ",\"g\":" << static_cast<int>(m_chatLog[i].g)
           << ",\"b\":" << static_cast<int>(m_chatLog[i].b) << "}";
    }
    os << "]}";
    return os.str();
}

}  // namespace mta_port::client_logic
