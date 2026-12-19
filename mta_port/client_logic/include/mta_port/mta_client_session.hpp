/*****************************************************************************
 *  mta_port/client_logic — Session Client Protocole Réel MTA:SA (CPacketHandler)
 *  Implémente la machine à états et les paquets exacts de
 *  upstream/mtasa-blue/Server/mods/deathmatch/logic/packets :
 *    - Handshake 4 étapes (JOIN -> MOD_NAME -> JOINDATA -> JOIN_COMPLETE -> RPC -> JOINEDGAME)
 *    - PACKET_ID_ENTITY_ADD / PACKET_ID_ENTITY_REMOVE (véhicules, objets, peds, dummies)
 *    - PACKET_ID_PLAYER_SPAWN / PACKET_ID_PLAYER_LIST / PACKET_ID_PLAYER_QUIT
 *    - PACKET_ID_PLAYER_PURESYNC (TX client->serveur & RX serveur->client)
 *    - PACKET_ID_VEHICLE_PURESYNC (RX serveur->client)
 *    - PACKET_ID_LUA_EVENT (triggerClientEvent RX & triggerServerEvent TX)
 *    - PACKET_ID_RESOURCE_START / RESOURCE_STOP / CHAT_ECHO / COMMAND
 *  Licence : GNU GPLv3
 *****************************************************************************/
#pragma once

#include "mta_port/client_element.hpp"
#include "mta_port/client_lua_manager.hpp"
#include "mta_port/client_resource_manager.hpp"
#include "mta_port/open_client_net.hpp"

#include <CZoneNames.h>
#include <net/Packets.h>

#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace mta_port::client_logic {

enum class MtaSessionStatus {
    DISCONNECTED = 0,
    CONNECTING,
    CONNECTED,
    JOINING,
    JOINED
};

const char* MtaSessionStatusToString(MtaSessionStatus status);

struct MtaSessionStats {
    uint64_t packetsReceived{0};
    uint64_t packetsSent{0};
    uint64_t chatMessagesReceived{0};
    uint64_t resourcesStarted{0};
    uint64_t entitiesAdded{0};
    uint64_t entitiesRemoved{0};
    uint64_t luaEventsReceived{0};
    uint64_t luaEventsSent{0};
    uint64_t pureSyncsSent{0};
    uint64_t pureSyncsReceived{0};
};

struct ReceivedLuaEventRecord {
    std::string eventName;
    ElementID sourceId{INVALID_ELEMENT_ID};
    std::vector<std::string> args;
};

// Snapshot léger d'une entité MTA synchronisée pour le rendu OpenGL ES 3.0 & l'UI contextuelle
struct SyncedWorldEntity {
    uint32_t elementId{INVALID_ELEMENT_ID};
    eClientEntityType type{eClientEntityType::UNKNOWN};
    uint16_t modelId{0};
    std::string name;
    float x{0.0f}, y{0.0f}, z{0.0f};
    float rotX{0.0f}, rotY{0.0f}, rotZ{0.0f};  // degrés pour véhicules/objets, Z degrés pour joueurs
    float health{100.0f};
    uint8_t colorR{255}, colorG{255}, colorB{255};
    bool isLocalPlayer{false};
};

struct PendingSpawnPoint {
    bool valid{false};
    float x{0.0f}, y{0.0f}, z{0.0f};
    float rotDeg{0.0f};
    uint16_t skinModel{0};
};

class MtaClientSession {
public:
    MtaClientSession();
    ~MtaClientSession();

    MtaClientSession(const MtaClientSession&) = delete;
    MtaClientSession& operator=(const MtaClientSession&) = delete;

    // Connexion au véritable serveur MTA:SA (mta-server64 + net.so open-source)
    bool connect(
        const std::string& host,
        unsigned short port,
        const std::string& nickname,
        const std::string& password = {});
    void disconnect();

    // Boucle de traitement réseau (à appeler régulièrement : 20-60 Hz Android ou boucle CLI)
    void pulse();

    // Commandes, chat, événements Lua (triggerServerEvent) et synchronisation joueur temps réel
    bool sendCommand(const std::string& commandLine);
    bool sendChatMessage(const std::string& message);
    bool sendServerEvent(
        const std::string& eventName,
        ElementID sourceId,
        const std::vector<std::string>& args = {});
    bool sendPlayerPureSync(
        float x, float y, float z,
        float rotRad,
        float vx = 0.0f, float vy = 0.0f, float vz = 0.0f,
        float camYawRad = 0.0f, float camPitchRad = 0.0f,
        float health = 100.0f, float armor = 0.0f);

    // Accesseurs d'état
    MtaSessionStatus status() const;
    std::string serverHost() const;
    unsigned short serverPort() const;
    std::string serverName() const;
    std::string serverVersionText() const;
    std::string serverVersionSortable() const;
    std::string localNick() const;
    ElementID localPlayerId() const;
    ElementID rootElementId() const;
    unsigned char localSyncTimeContext() const;
    std::string disconnectReason() const;
    std::vector<ClientChatLine> chatLog() const;
    std::vector<ReceivedLuaEventRecord> recentLuaEvents() const;
    std::vector<SyncedWorldEntity> syncedWorldEntities() const;
    PendingSpawnPoint consumePendingSpawnPoint();
    MtaSessionStats stats() const;

    MtaClientElementManager& elements() noexcept { return m_elements; }
    MtaClientLuaManager& luaManager() noexcept { return m_luaManager; }
    MtaClientResourceManager& resourceManager() noexcept { return m_resourceManager; }
    CZoneNames& zones() noexcept { return m_zones; }

    // Sérialise l'état complet de la session MTA réelle (dont entités & événements) en JSON pour l'UI Android JNI
    std::string buildSessionSnapshotJson() const;

private:
    static bool StaticPacketRouter(unsigned char ucPacketID, NetBitStreamInterface& bitStream);
    bool handleIncomingPacket(unsigned char ucPacketID, NetBitStreamInterface& bitStream);

    void sendPlayerJoinPacket();
    void sendPlayerJoinDataPacket();
    void sendRpcPacket(unsigned char rpcId);

    void onPacketModName(NetBitStreamInterface& bitStream);
    void onPacketServerConnectComplete(NetBitStreamInterface& bitStream);
    void onPacketServerJoinedGame(NetBitStreamInterface& bitStream);
    void onPacketServerDisconnected(NetBitStreamInterface& bitStream);
    void onPacketChatEcho(NetBitStreamInterface& bitStream);
    void onPacketConsoleEcho(NetBitStreamInterface& bitStream);
    void onPacketDebugEcho(NetBitStreamInterface& bitStream);
    void onPacketPlayerList(NetBitStreamInterface& bitStream);
    void onPacketPlayerSpawn(NetBitStreamInterface& bitStream);
    void onPacketPlayerQuit(NetBitStreamInterface& bitStream);
    void onPacketPlayerPureSync(NetBitStreamInterface& bitStream);
    void onPacketVehiclePureSync(NetBitStreamInterface& bitStream);
    void onPacketLuaEvent(NetBitStreamInterface& bitStream);
    void onPacketResourceStart(NetBitStreamInterface& bitStream);
    void onPacketResourceStop(NetBitStreamInterface& bitStream);
    void onPacketEntityAdd(NetBitStreamInterface& bitStream);
    void onPacketEntityRemove(NetBitStreamInterface& bitStream);

    void appendChatLineLocked(const ClientChatLine& line);

    mutable std::recursive_mutex m_mutex;
    CZoneNames m_zones;
    MtaClientElementManager m_elements;
    MtaClientLuaManager m_luaManager;
    MtaClientResourceManager m_resourceManager;
    mta_port::net::OpenMtaClientNet m_net;

    MtaSessionStatus m_status{MtaSessionStatus::DISCONNECTED};
    std::string m_host;
    unsigned short m_port{22003};
    std::string m_nick{"AndroidPlayer"};
    std::string m_password;
    std::string m_modName;
    std::string m_serverName;
    std::string m_serverVersionText;
    std::string m_serverVersionSortable;
    std::string m_disconnectReason;
    unsigned short m_httpDownloadPort{0};
    std::string m_httpDownloadUrl;
    ElementID m_localPlayerId{INVALID_ELEMENT_ID};
    ElementID m_rootElementId{INVALID_ELEMENT_ID};
    unsigned char m_localSyncTimeContext{1};
    PendingSpawnPoint m_pendingSpawn{};
    std::vector<ClientChatLine> m_chatLog;
    std::vector<ReceivedLuaEventRecord> m_recentLuaEvents;
    MtaSessionStats m_stats{};
    std::chrono::steady_clock::time_point m_lastJoinAttempt{};
};

}  // namespace mta_port::client_logic
