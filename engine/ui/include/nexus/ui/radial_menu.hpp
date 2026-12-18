#pragma once

#include "nexus/config/server_profile.hpp"
#include "nexus/core/event_bus.hpp"
#include "nexus/core/interaction_engine.hpp"
#include "nexus/core/permissions.hpp"
#include "nexus/core/types.hpp"

#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace nexus::ui {

struct RadialResolvedSlice {
    std::string id{};
    std::string label{};
    std::string icon{};
    std::string accentColor{};
    bool isSubmenu{false};
    bool enabled{true};
    std::string disabledReason{};
    std::string actionId{};
    std::string submenuId{};
    float startAngleDeg{0.0f}; // 0 deg = top (12 o'clock), clockwise [0, 360)
    float endAngleDeg{0.0f};
};

struct RadialDispatchRequest {
    std::string actionId{};
    core::EntityId actorId{core::kInvalidEntityId};
    core::EntityId targetId{core::kInvalidEntityId};
    std::string clientEvent{};
    std::string requiredPermission{};
    std::string serverFunction{};
    std::string expectedVisualFeedback{};
};

/**
 * Generic, multi-level, touch-driven Radial Menu Engine.
 * Supports:
 *  - Dynamic contextual menus (auto-built from ContextualCandidate) AND server-configured named menus
 *  - Nested submenus with breadcrumb back-navigation
 *  - Polar touch math (center, outerRadius, deadzoneRatio -> active slice index)
 *  - Automatic permission & state filtering
 *  - Full 5-way dispatch (Action -> ClientEvent -> Permission -> ServerFunction -> VisualFeedback)
 */
class RadialMenuEngine {
public:
    using NetworkDispatcher = std::function<void(const RadialDispatchRequest&)>;

    void clear();
    void loadFromProfile(const config::ServerProfile& profile);
    void setNetworkDispatcher(NetworkDispatcher dispatcher) { networkDispatcher_ = std::move(dispatcher); }

    bool openNamedMenu(
        const std::string& menuId,
        core::EntityId actorId,
        core::EntityId targetId,
        const core::ElementTree& world,
        const core::PermissionEngine& permissions,
        const core::ContextualInteractionEngine& interactions);

    bool openContextualMenu(
        core::EntityId actorId,
        const core::ContextualCandidate& candidate,
        const config::ThemeConfig& theme);

    bool navigateBack(
        const core::ElementTree& world,
        const core::PermissionEngine& permissions,
        const core::ContextualInteractionEngine& interactions);

    void close();

    bool isOpen() const noexcept { return isOpen_; }
    const std::string& activeMenuTitle() const noexcept { return activeTitle_; }
    const std::vector<RadialResolvedSlice>& activeSlices() const noexcept { return activeSlices_; }
    int highlightedIndex() const noexcept { return highlightedIndex_; }
    float deadzoneRatio() const noexcept { return activeDeadzoneRatio_; }

    /**
     * Updates touch drag relative to radial center normalized by outer radius:
     * dxNorm, dyNorm in [-1.5 .. +1.5], where (0, -1) is 12 o'clock (up on Android screen).
     * Returns highlighted slice index, or -1 if inside deadzone (cancel zone).
     */
    int updateTouchVector(float dxNorm, float dyNorm) noexcept;

    /**
     * Releases touch / confirms current highlighted slice:
     *  - If in deadzone (-1): cancels/closes (or navigates back if in submenu).
     *  - If submenu slice: opens submenu seamlessly.
     *  - If leaf action slice & enabled: emits local client EventBus event AND invokes NetworkDispatcher.
     */
    core::Result<RadialDispatchRequest> commitSelection(
        const core::ElementTree& world,
        const core::PermissionEngine& permissions,
        const core::ContextualInteractionEngine& interactions,
        core::EventBus& clientEventBus);

private:
    bool buildResolvedSlices(
        const config::RadialMenuDefinition& def,
        const core::ElementTree& world,
        const core::PermissionEngine& permissions,
        const core::ContextualInteractionEngine& interactions);

    static void assignSliceAngles(std::vector<RadialResolvedSlice>& slices) noexcept;

    std::unordered_map<std::string, config::RadialMenuDefinition> menus_{};
    config::ThemeConfig theme_{};
    NetworkDispatcher networkDispatcher_{};

    bool isOpen_{false};
    core::EntityId actorId_{core::kInvalidEntityId};
    core::EntityId targetId_{core::kInvalidEntityId};
    std::vector<std::string> menuStack_{};
    std::string activeTitle_{};
    float activeDeadzoneRatio_{0.22f};
    std::vector<RadialResolvedSlice> activeSlices_{};
    int highlightedIndex_{-1};
};

} // namespace nexus::ui
