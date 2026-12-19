/*****************************************************************************
 *  mta_port/client_logic — Implémentation de la session client MTA:SA réelle
 *  Conforme bit-à-bit aux paquets de upstream/mtasa-blue/Server/mods/deathmatch.
 *  Licence : GNU GPLv3
 *****************************************************************************/
#define MTA_CLIENT 1

#include "mta_port/mta_client_session.hpp"

#include <enums/HTTPDownloadType.h>
#include <net/SyncStructures.h>
#include <version.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <sstream>

namespace mta_port::client_logic {

namespace {

// Pointeur actif pour le callback C PPACKETHANDLER de Client/sdk/net/CNet.h
MtaClientSession* gActiveSession = nullptr;
std::mutex gRouterMutex;

constexpr unsigned char kRpcPlayerInGameNotice = 0;
constexpr unsigned char kRpcInitialDataStream = 1;
constexpr unsigned char kGameVersionEu10 = 5;  // eGameVersion::VERSION_EU_10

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
          [this](const std::string& ev, ElementID /*src*/, const std::vector<std::string>& args) {
              // Relais simple de triggerServerEvent vers commande si connecté
              std::string cmd = ev;
              for (const auto& a : args) {
                  cmd += " ";
                  cmd += a;
              }
              sendCommand(cmd);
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
    m_chatLog.clear();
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
        case PACKET_ID_PLAYER_QUIT:
            onPacketPlayerQuit(bitStream);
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
    // Supprime d'éventuels octets nuls finaux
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
    bool showInChat = false;
    if (!bitStream.ReadBit(showInChat)) return;
    // Lit au minimum le premier joueur présent dans la liste
    if (bitStream.GetNumberOfUnreadBits() < 32) return;
    ElementID pid;
    unsigned char timeSyncCtx = 0;
    unsigned char nickLen = 0;
    if (!bitStream.Read(pid) || !bitStream.Read(timeSyncCtx) || !bitStream.Read(nickLen)) return;
    if (nickLen == 0 || nickLen > MAX_PLAYER_NICK_LENGTH) return;
    std::string nick(nickLen, '\0');
    if (!bitStream.Read(nick.data(), nickLen)) return;
    if (pid != m_localPlayerId && pid != INVALID_ELEMENT_ID) {
        CClientEntity* remote = m_elements.createElement(pid, eClientEntityType::PLAYER, nick, m_elements.rootElement());
        m_luaManager.triggerEvent("onClientPlayerJoin", remote, {nick});
    }
}

void MtaClientSession::onPacketPlayerQuit(NetBitStreamInterface& bitStream) {
    ElementID pid;
    SQuitReasonSync reason;
    if (!bitStream.Read(pid)) return;
    bitStream.Read(&reason);
    if (pid != m_localPlayerId && pid != INVALID_ELEMENT_ID) {
        if (CClientEntity* remote = m_elements.findById(pid)) {
            m_luaManager.triggerEvent("onClientPlayerQuit", remote, {std::to_string(reason.data.uiQuitReason)});
        }
        m_elements.destroyElement(pid);
    }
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
    unsigned int numEntities = 0;
    if (!bitStream.ReadCompressed(numEntities)) return;
    m_stats.entitiesAdded += numEntities;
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

std::string MtaClientSession::disconnectReason() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_disconnectReason;
}

std::vector<ClientChatLine> MtaClientSession::chatLog() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_chatLog;
}

MtaSessionStats MtaClientSession::stats() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    return m_stats;
}

std::string MtaClientSession::buildSessionSnapshotJson() const {
    std::lock_guard<std::recursive_mutex> lock(m_mutex);
    std::ostringstream os;
    os << "{"
       << "\"status\":\"" << MtaSessionStatusToString(m_status) << "\","
       << "\"host\":\"" << escapeJson(m_host) << "\","
       << "\"port\":" << m_port << ","
       << "\"nick\":\"" << escapeJson(m_nick) << "\","
       << "\"mod_name\":\"" << escapeJson(m_modName) << "\","
       << "\"server_name\":\"" << escapeJson(m_serverName) << "\","
       << "\"server_version\":\"" << escapeJson(m_serverVersionText) << "\","
       << "\"local_player_id\":" << m_localPlayerId.Value() << ","
       << "\"root_element_id\":" << m_rootElementId.Value() << ","
       << "\"disconnect_reason\":\"" << escapeJson(m_disconnectReason) << "\","
       << "\"packets_received\":" << m_stats.packetsReceived << ","
       << "\"packets_sent\":" << m_stats.packetsSent << ","
       << "\"elements_count\":" << m_elements.count() << ","
       << "\"resources\":[";
    const auto& resources = m_resourceManager.resources();
    for (std::size_t i = 0; i < resources.size(); ++i) {
        if (i > 0) os << ",";
        os << "{\"name\":\"" << escapeJson(resources[i].name)
           << "\",\"net_id\":" << resources[i].netId
           << ",\"root_id\":" << resources[i].rootElementId.Value() << "}";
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
