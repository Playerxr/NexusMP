#pragma once

#include "nexus/config/server_profile.hpp"
#include "nexus/core/element_tree.hpp"
#include "nexus/core/event_bus.hpp"
#include "nexus/core/interaction_engine.hpp"
#include "nexus/core/permissions.hpp"
#include "nexus/net/protocol.hpp"
#include "nexus/net/udp_transport.hpp"
#include "nexus/scripting/resource_manager.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>

namespace nexus::server {

struct ClientSession {
    net::UdpEndpoint endpoint{};
    core::EntityId playerEntityId{core::kInvalidEntityId};
    std::string playerName{};
    std::string assignedRole{};
    std::uint32_t lastMoveSequence{0};
    std::uint32_t txSequence{1};
};

/**
 * Authoritative Multiplayer Server Engine.
 * Responsibilities:
 *  - Hosts a validated ServerProfile & modular Lua 5.4 resources
 *  - Manages connected player sessions over non-blocking UDP
 *  - Validates movement packets against profile speed budgets (anti-speedhack/teleport)
 *  - Re-validates RBAC permissions & 3D spatial proximity before executing any Lua server action
 *  - Broadcasts state deltas and world snapshots to connected clients
 */
class DedicatedServer {
public:
    DedicatedServer();

    core::Status boot(
        const std::string& profilePath,
        const std::string& resourcesDir,
        std::uint16_t udpPort = 0);

    void shutdown();

    void tick();

    std::uint16_t boundPort() const noexcept { return transport_.localPort(); }
    const config::ServerProfile& profile() const noexcept { return profile_; }
    core::ElementTree& world() noexcept { return world_; }
    const core::ElementTree& world() const noexcept { return world_; }
    core::PermissionEngine& permissions() noexcept { return permissions_; }
    scripting::ResourceManager& resources() noexcept { return resourceManager_; }
    std::size_t sessionCount() const noexcept { return sessions_.size(); }

    core::EntityId spawnWorldEntity(
        core::EntityType type,
        const std::string& tag,
        const std::string& displayName,
        const core::Vec3& position,
        core::EntityId ownerId = core::kInvalidEntityId);

private:
    void handleDatagram(const net::UdpDatagram& dgram);
    void handleClientHello(const net::UdpEndpoint& sender, core::BitStream& bs);
    void handlePlayerPureSync(const net::UdpEndpoint& sender, std::uint32_t seq, core::BitStream& bs);
    void handleActionRequest(const net::UdpEndpoint& sender, core::BitStream& bs);
    void handleChatMessage(const net::UdpEndpoint& sender, core::BitStream& bs);
    void handleCustomLuaEvent(const net::UdpEndpoint& sender, core::BitStream& bs);
    void handleDisconnect(const net::UdpEndpoint& sender);

    void sendChatTo(core::EntityId targetOrRoot, const std::string& text, std::uint8_t r, std::uint8_t g, std::uint8_t b);
    void sendClientEventTo(const std::string& eventName, core::EntityId src, core::EntityId targetOrRoot, const std::string& arg);
    void broadcastWorldSnapshot();
    void broadcastBytes(const std::vector<std::uint8_t>& packet, const std::string& excludeEndpointKey = "");

    config::ServerProfile profile_{};
    std::string profileSha256_{};
    core::ElementTree world_{};
    core::PermissionEngine permissions_{};
    core::ContextualInteractionEngine interactions_{};
    core::EventBus eventBus_{};
    scripting::ResourceManager resourceManager_;
    net::UdpTransport transport_{};
    std::unordered_map<std::string, ClientSession> sessions_{};
    std::uint64_t antiCheatRejections_{0};
};

} // namespace nexus::server
