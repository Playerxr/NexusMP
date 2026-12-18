#pragma once

#include "nexus/core/element_tree.hpp"
#include "nexus/core/permissions.hpp"
#include "nexus/core/types.hpp"

#include <string>
#include <unordered_map>
#include <vector>

namespace nexus::core {

/**
 * 5-way binding contract connecting:
 *  1. Action (actionId, label, icon)
 *  2. Client Event (clientEvent)
 *  3. Permission (requiredPermission + optional ownership/override)
 *  4. Server Function (serverFunction in "resource:fn" format)
 *  5. Player Visual Feedback (visualFeedback token)
 */
struct ActionBinding {
    std::string actionId{};
    std::string label{};
    std::string icon{};
    std::string category{};
    EntityType targetType{EntityType::Unknown};
    std::string requiredTargetTag{}; // empty = any tag of targetType
    std::string clientEvent{};
    std::string requiredPermission{};
    std::string serverFunction{};
    std::string visualFeedback{};
    bool requiresOwnership{false};
    std::string overridePermission{};
    float maxDistanceMeters{3.5f};
    std::unordered_map<std::string, std::string> requiredTargetStates{};
    std::unordered_map<std::string, std::string> forbiddenTargetStates{};
};

struct ContextualCandidate {
    EntityId targetId{kInvalidEntityId};
    EntityType targetType{EntityType::Unknown};
    std::string targetName{};
    float distanceMeters{0.0f};
    float focusScore{0.0f}; // higher = closer and better aligned with camera/player forward vector
    std::vector<ActionBinding> availableActions{};
};

/**
 * Contextual Interaction Engine eliminating mandatory text commands on mobile.
 * Scans nearby world entities, evaluates permissions, ownership, target states,
 * and 3D view cone alignment to surface context-appropriate actions automatically.
 */
class ContextualInteractionEngine {
public:
    void clear();

    void setGlobalRadius(float radiusMeters) noexcept { globalSearchRadius_ = radiusMeters; }
    float globalRadius() const noexcept { return globalSearchRadius_; }

    bool registerAction(ActionBinding binding);
    const ActionBinding* findAction(const std::string& actionId) const noexcept;
    const std::vector<ActionBinding>& allActions() const noexcept { return actionsOrder_; }

    /**
     * Evaluates whether a specific actor is allowed to execute actionId on target right now.
     * Used BOTH client-side (to populate UI/Radial Menu) and server-side (authoritative anti-cheat check).
     */
    Status validateAction(
        EntityId actorId,
        EntityId targetId,
        const std::string& actionId,
        const ElementTree& world,
        const PermissionEngine& permissions,
        float distanceToleranceMeters = 0.0f) const;

    /**
     * Returns prioritized nearby targets and their permitted actions for actorId.
     */
    std::vector<ContextualCandidate> detectContext(
        EntityId actorId,
        const ElementTree& world,
        const PermissionEngine& permissions) const;

private:
    float globalSearchRadius_{6.0f};
    std::vector<ActionBinding> actionsOrder_{};
    std::unordered_map<std::string, std::size_t> actionIndex_{};
};

} // namespace nexus::core
