#include "nexus/ui/radial_menu.hpp"

#include <cmath>

namespace nexus::ui {

namespace {
constexpr float kPi = 3.14159265358979323846f;
}

void RadialMenuEngine::clear() {
    menus_.clear();
    close();
}

void RadialMenuEngine::loadFromProfile(const config::ServerProfile& profile) {
    clear();
    theme_ = profile.theme;
    for (const auto& m : profile.radialMenus) {
        menus_[m.menuId] = m;
    }
}

void RadialMenuEngine::close() {
    isOpen_ = false;
    actorId_ = core::kInvalidEntityId;
    targetId_ = core::kInvalidEntityId;
    menuStack_.clear();
    activeTitle_.clear();
    activeSlices_.clear();
    highlightedIndex_ = -1;
}

void RadialMenuEngine::assignSliceAngles(std::vector<RadialResolvedSlice>& slices) noexcept {
    if (slices.empty()) return;
    const float step = 360.0f / static_cast<float>(slices.size());
    for (std::size_t i = 0; i < slices.size(); ++i) {
        slices[i].startAngleDeg = static_cast<float>(i) * step;
        slices[i].endAngleDeg = static_cast<float>(i + 1) * step;
    }
}

bool RadialMenuEngine::buildResolvedSlices(
    const config::RadialMenuDefinition& def,
    const core::ElementTree& world,
    const core::PermissionEngine& permissions,
    const core::ContextualInteractionEngine& interactions) {
    activeSlices_.clear();
    activeTitle_ = def.title;
    activeDeadzoneRatio_ = def.deadzoneRatio;
    highlightedIndex_ = -1;

    for (const auto& s : def.slices) {
        RadialResolvedSlice rs{};
        rs.id = s.id;
        rs.label = s.label;
        rs.icon = s.icon;
        rs.accentColor = s.accentColor.empty() ? theme_.primaryColor : s.accentColor;

        if (!s.submenuId.empty()) {
            rs.isSubmenu = true;
            rs.submenuId = s.submenuId;
            rs.enabled = (menus_.find(s.submenuId) != menus_.end());
            if (!rs.enabled) rs.disabledReason = "Submenu unavailable";
        } else {
            rs.isSubmenu = false;
            rs.actionId = s.actionId;
            const auto st = interactions.validateAction(actorId_, targetId_, s.actionId, world, permissions);
            rs.enabled = st.ok;
            if (!st.ok) rs.disabledReason = st.error;
        }
        activeSlices_.push_back(std::move(rs));
    }

    assignSliceAngles(activeSlices_);
    return !activeSlices_.empty();
}

bool RadialMenuEngine::openNamedMenu(
    const std::string& menuId,
    core::EntityId actorId,
    core::EntityId targetId,
    const core::ElementTree& world,
    const core::PermissionEngine& permissions,
    const core::ContextualInteractionEngine& interactions) {
    const auto it = menus_.find(menuId);
    if (it == menus_.end()) {
        return false;
    }
    actorId_ = actorId;
    targetId_ = targetId;
    menuStack_.clear();
    menuStack_.push_back(menuId);
    isOpen_ = buildResolvedSlices(it->second, world, permissions, interactions);
    return isOpen_;
}

bool RadialMenuEngine::openContextualMenu(
    core::EntityId actorId,
    const core::ContextualCandidate& candidate,
    const config::ThemeConfig& theme) {
    if (candidate.availableActions.empty()) {
        return false;
    }
    theme_ = theme;
    actorId_ = actorId;
    targetId_ = candidate.targetId;
    menuStack_.clear();
    activeTitle_ = candidate.targetName;
    activeDeadzoneRatio_ = 0.22f;
    activeSlices_.clear();
    highlightedIndex_ = -1;

    for (const auto& act : candidate.availableActions) {
        RadialResolvedSlice rs{};
        rs.id = act.actionId;
        rs.label = act.label;
        rs.icon = act.icon;
        rs.accentColor = theme_.primaryColor;
        rs.isSubmenu = false;
        rs.enabled = true;
        rs.actionId = act.actionId;
        activeSlices_.push_back(std::move(rs));
    }
    assignSliceAngles(activeSlices_);
    isOpen_ = true;
    return true;
}

bool RadialMenuEngine::navigateBack(
    const core::ElementTree& world,
    const core::PermissionEngine& permissions,
    const core::ContextualInteractionEngine& interactions) {
    if (menuStack_.size() <= 1) {
        close();
        return false;
    }
    menuStack_.pop_back();
    const auto it = menus_.find(menuStack_.back());
    if (it == menus_.end()) {
        close();
        return false;
    }
    return buildResolvedSlices(it->second, world, permissions, interactions);
}

int RadialMenuEngine::updateTouchVector(float dxNorm, float dyNorm) noexcept {
    if (!isOpen_ || activeSlices_.empty()) {
        highlightedIndex_ = -1;
        return -1;
    }
    const float radius = std::sqrt(dxNorm * dxNorm + dyNorm * dyNorm);
    if (radius < activeDeadzoneRatio_) {
        highlightedIndex_ = -1;
        return -1;
    }

    // Screen coordinates: +X is right, -Y is up (12 o'clock = 0 deg, clockwise)
    float angleDeg = std::atan2(dxNorm, -dyNorm) * (180.0f / kPi);
    if (angleDeg < 0.0f) {
        angleDeg += 360.0f;
    }
    const float step = 360.0f / static_cast<float>(activeSlices_.size());
    int idx = static_cast<int>(angleDeg / step);
    if (idx < 0) idx = 0;
    if (idx >= static_cast<int>(activeSlices_.size())) {
        idx = static_cast<int>(activeSlices_.size()) - 1;
    }
    highlightedIndex_ = idx;
    return highlightedIndex_;
}

core::Result<RadialDispatchRequest> RadialMenuEngine::commitSelection(
    const core::ElementTree& world,
    const core::PermissionEngine& permissions,
    const core::ContextualInteractionEngine& interactions,
    core::EventBus& clientEventBus) {
    if (!isOpen_) {
        return core::Result<RadialDispatchRequest>::failure("Radial menu is not open");
    }
    if (highlightedIndex_ < 0 || highlightedIndex_ >= static_cast<int>(activeSlices_.size())) {
        navigateBack(world, permissions, interactions);
        return core::Result<RadialDispatchRequest>::failure("Cancelled in deadzone");
    }

    const RadialResolvedSlice chosen = activeSlices_[static_cast<std::size_t>(highlightedIndex_)];
    if (!chosen.enabled) {
        return core::Result<RadialDispatchRequest>::failure(
            "Action disabled: " + (chosen.disabledReason.empty() ? chosen.label : chosen.disabledReason));
    }

    if (chosen.isSubmenu) {
        const auto it = menus_.find(chosen.submenuId);
        if (it == menus_.end()) {
            return core::Result<RadialDispatchRequest>::failure("Submenu not found: " + chosen.submenuId);
        }
        menuStack_.push_back(chosen.submenuId);
        buildResolvedSlices(it->second, world, permissions, interactions);
        return core::Result<RadialDispatchRequest>::failure("SUBMENU_OPENED:" + chosen.submenuId);
    }

    const auto* binding = interactions.findAction(chosen.actionId);
    if (!binding) {
        return core::Result<RadialDispatchRequest>::failure("Action binding missing: " + chosen.actionId);
    }

    const auto valid = interactions.validateAction(actorId_, targetId_, binding->actionId, world, permissions);
    if (!valid.ok) {
        return core::Result<RadialDispatchRequest>::failure(valid.error);
    }

    RadialDispatchRequest req{};
    req.actionId = binding->actionId;
    req.actorId = actorId_;
    req.targetId = targetId_;
    req.clientEvent = binding->clientEvent;
    req.requiredPermission = binding->requiredPermission;
    req.serverFunction = binding->serverFunction;
    req.expectedVisualFeedback = binding->visualFeedback;

    // Emit local client event so UI/Camera/Sound resources can react immediately
    if (!req.clientEvent.empty()) {
        core::EventPayload ev{};
        ev.name = req.clientEvent;
        ev.sourceEntity = req.actorId;
        ev.targetEntity = req.targetId;
        ev.args["action_id"] = req.actionId;
        ev.args["visual_feedback"] = req.expectedVisualFeedback;
        if (!clientEventBus.emit(ev)) {
            return core::Result<RadialDispatchRequest>::failure("Cancelled by client event handler");
        }
    }

    if (networkDispatcher_) {
        networkDispatcher_(req);
    }

    close();
    return core::Result<RadialDispatchRequest>::success(std::move(req));
}

} // namespace nexus::ui
