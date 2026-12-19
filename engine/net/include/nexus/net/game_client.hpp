#pragma once

#include "nexus/config/server_profile.hpp"
#include "nexus/core/element_tree.hpp"
#include "nexus/core/event_bus.hpp"
#include "nexus/core/interaction_engine.hpp"
#include "nexus/core/permissions.hpp"
#include "nexus/net/protocol.hpp"
#include "nexus/net/udp_transport.hpp"
#include "nexus/scripting/resource_manager.hpp"
#include "nexus/ui/radial_menu.hpp"
#include "nexus/ui/ui_state.hpp"

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <vector>

namespace nexus::client {

struct ChatLine {
    std::string text{};
    std::uint8_t r{240};
    std::uint8_t g{244};
    std::uint8_t b{248};
};

/**
 * Shared Native Client Runtime (compiled identically on Desktop Simulation & Android NDK ARM64).
 * Connects to any NexusMP server, dynamically receives and validates the ServerProfile,
 * reconfigures Theme/HUD/Permissions/RadialMenus/ClientResources on the fly without restarting
 * the core engine, and drives contextual interactions + touch radial menu selection.
 */
class GameClient {
public:
    GameClient();

    void setResourcesRoot(std::string dir) { resourcesDir_ = std::move(dir); }

    core::Status connectToServer(
        const std::string& host,
        std::uint16_t port,
        const std::string& playerName,
        const std::string& requestedRole = "");

    void disconnect();
    void tick();

    bool isConnected() const noexcept { return connected_; }
    core::EntityId localPlayerId() const noexcept { return localPlayerId_; }
    const std::string& assignedRole() const noexcept { return assignedRole_; }

    const config::ServerProfile& activeProfile() const noexcept { return activeProfile_; }
    const core::ElementTree& world() const noexcept { return world_; }
    const core::PermissionEngine& permissions() const noexcept { return permissions_; }
    const core::ContextualInteractionEngine& interactions() const noexcept { return interactions_; }
    core::EventBus& eventBus() noexcept { return eventBus_; }
    ui::RadialMenuEngine& radialMenu() noexcept { return radialMenu_; }
    const ui::RadialMenuEngine& radialMenu() const noexcept { return radialMenu_; }
    ui::UiStateController& uiState() noexcept { return uiState_; }
    const ui::UiStateController& uiState() const noexcept { return uiState_; }

    void sendLocalMovement(const core::Vec3& newPos, const core::Vec3& forward, float dtSec = 0.05f);

    std::vector<core::ContextualCandidate> scanNearbyInteractions() const;

    std::uint32_t sendActionRequest(const std::string& actionId, core::EntityId targetEntityId);
    void sendChatOrCommand(const std::string& text);
    void triggerServerEvent(const std::string& eventName, const std::string& arg = "");

    const std::deque<ChatLine>& chatLog() const noexcept { return chatLog_; }
    std::optional<net::ActionResultPacket> popLastActionResult();

private:
    void handleDatagram(const net::UdpDatagram& dgram);
    void handleServerWelcome(core::BitStream& bs);
    void handleWorldSnapshot(core::BitStream& bs);
    void handlePlayerPureSync(core::BitStream& bs);
    void handleEntityStateDelta(core::BitStream& bs);
    void handleActionResult(core::BitStream& bs);
    void handleChatMessage(core::BitStream& bs);
    void handleCustomLuaEvent(core::BitStream& bs);

    std::string resourcesDir_{"resources"};
    net::UdpTransport transport_{};
    net::UdpEndpoint serverEndpoint_{};
    bool connected_{false};
    core::EntityId localPlayerId_{core::kInvalidEntityId};
    std::string assignedRole_{};
    std::uint32_t txSequence_{1};
    std::uint32_t nextRequestId_{1};

    config::ServerProfile activeProfile_{};
    core::ElementTree world_{};
    core::PermissionEngine permissions_{};
    core::ContextualInteractionEngine interactions_{};
    core::EventBus eventBus_{};
    scripting::ResourceManager clientResources_;
    ui::RadialMenuEngine radialMenu_{};
    ui::UiStateController uiState_{};
    std::deque<ChatLine> chatLog_{};
    std::optional<net::ActionResultPacket> lastActionResult_{};
};

} // namespace nexus::client
