/*****************************************************************************
 *  mta_port/client_logic — Session Client Protocole Réel MTA:SA (CPacketHandler)
 *  Implémente la machine à états et les paquets exacts de
 *  upstream/mtasa-blue/Client/mods/deathmatch/logic/{CClientGame,CPacketHandler}
 *  au-dessus de OpenMtaClientNet (CNet GPLv3).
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

    // Boucle de traitement réseau (à appeler régulièrement : 60 Hz Android ou boucle CLI)
    void pulse();

    // Commandes et messages joueur -> serveur réel (PACKET_ID_COMMAND / Lua client)
    bool sendCommand(const std::string& commandLine);
    bool sendChatMessage(const std::string& message);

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
    std::string disconnectReason() const;
    std::vector<ClientChatLine> chatLog() const;
    MtaSessionStats stats() const;

    MtaClientElementManager& elements() noexcept { return m_elements; }
    MtaClientLuaManager& luaManager() noexcept { return m_luaManager; }
    MtaClientResourceManager& resourceManager() noexcept { return m_resourceManager; }
    CZoneNames& zones() noexcept { return m_zones; }

    // Sérialise l'état complet de la session MTA réelle en JSON pour l'UI Android JNI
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
    void onPacketPlayerQuit(NetBitStreamInterface& bitStream);
    void onPacketResourceStart(NetBitStreamInterface& bitStream);
    void onPacketResourceStop(NetBitStreamInterface& bitStream);
    void onPacketEntityAdd(NetBitStreamInterface& bitStream);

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
    std::vector<ClientChatLine> m_chatLog;
    MtaSessionStats m_stats{};
    std::chrono::steady_clock::time_point m_lastJoinAttempt{};
};

}  // namespace mta_port::client_logic
