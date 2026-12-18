#include "nexus/core/interaction_engine.hpp"

#include <algorithm>
#include <cmath>

namespace nexus::core {

void ContextualInteractionEngine::clear() {
    actionsOrder_.clear();
    actionIndex_.clear();
    globalSearchRadius_ = 6.0f;
}

bool ContextualInteractionEngine::registerAction(ActionBinding binding) {
    if (binding.actionId.empty() || binding.maxDistanceMeters <= 0.0f) {
        return false;
    }
    const auto it = actionIndex_.find(binding.actionId);
    if (it != actionIndex_.end()) {
        actionsOrder_[it->second] = std::move(binding);
        return true;
    }
    const std::size_t idx = actionsOrder_.size();
    actionIndex_[binding.actionId] = idx;
    actionsOrder_.push_back(std::move(binding));
    return true;
}

const ActionBinding* ContextualInteractionEngine::findAction(const std::string& actionId) const noexcept {
    const auto it = actionIndex_.find(actionId);
    if (it == actionIndex_.end()) {
        return nullptr;
    }
    return &actionsOrder_[it->second];
}

Status ContextualInteractionEngine::validateAction(
    EntityId actorId,
    EntityId targetId,
    const std::string& actionId,
    const ElementTree& world,
    const PermissionEngine& permissions,
    float distanceToleranceMeters) const {
    const auto* actor = world.find(actorId);
    if (!actor) {
        return Status::failure("Actor entity not found");
    }

    const auto* binding = findAction(actionId);
    if (!binding) {
        return Status::failure("Unknown action: " + actionId);
    }

    // Self-targeted actions (e.g. animations / personal phone quick actions)
    if (binding->targetType == EntityType::Unknown && (targetId == kInvalidEntityId || targetId == actorId)) {
        if (!permissions.hasPermission(actorId, binding->requiredPermission)) {
            return Status::failure("Missing permission: " + binding->requiredPermission);
        }
        return Status::success();
    }

    if (actorId == targetId) {
        return Status::failure("Cannot target self for world interaction");
    }

    const auto* target = world.find(targetId);
    if (!target) {
        return Status::failure("Target entity not found");
    }

    if (binding->targetType != EntityType::Unknown && target->type != binding->targetType) {
        return Status::failure("Target entity type mismatch");
    }

    if (!binding->requiredTargetTag.empty() && target->tag != binding->requiredTargetTag) {
        return Status::failure("Target tag mismatch");
    }

    const float dist = actor->position.distanceTo(target->position);
    if (dist > (binding->maxDistanceMeters + std::max(0.0f, distanceToleranceMeters))) {
        return Status::failure("Target out of range");
    }

    if (!permissions.hasPermission(actorId, binding->requiredPermission)) {
        return Status::failure("Missing permission: " + binding->requiredPermission);
    }

    if (binding->requiresOwnership && target->ownerId != actorId) {
        const bool hasOverride = !binding->overridePermission.empty() &&
                                 permissions.hasPermission(actorId, binding->overridePermission);
        if (!hasOverride) {
            return Status::failure("Actor does not own target entity");
        }
    }

    for (const auto& [stateKey, expectedVal] : binding->requiredTargetStates) {
        if (target->getState(stateKey) != expectedVal) {
            return Status::failure("Target state condition not met: " + stateKey);
        }
    }

    for (const auto& [stateKey, forbiddenVal] : binding->forbiddenTargetStates) {
        if (target->getState(stateKey) == forbiddenVal) {
            return Status::failure("Target in forbidden state: " + stateKey);
        }
    }

    return Status::success();
}

std::vector<ContextualCandidate> ContextualInteractionEngine::detectContext(
    EntityId actorId,
    const ElementTree& world,
    const PermissionEngine& permissions) const {
    const auto* actor = world.find(actorId);
    if (!actor) {
        return {};
    }

    const auto nearby = world.queryRadius(actor->position, globalSearchRadius_, actorId);
    std::vector<ContextualCandidate> candidates;

    const Vec3 forward = actor->forward.normalized();
    const bool hasForward = forward.lengthSquared() > 0.5f;

    for (const Element* target : nearby) {
        ContextualCandidate candidate{};
        candidate.targetId = target->id;
        candidate.targetType = target->type;
        candidate.targetName = target->displayName.empty() ? target->tag : target->displayName;
        candidate.distanceMeters = actor->position.distanceTo(target->position);

        for (const auto& binding : actionsOrder_) {
            if (binding.targetType == EntityType::Unknown) {
                continue; // self-actions are non-spatial
            }
            if (validateAction(actorId, target->id, binding.actionId, world, permissions).ok) {
                candidate.availableActions.push_back(binding);
            }
        }

        if (candidate.availableActions.empty()) {
            continue;
        }

        // Compute ergonomic mobile focus score combining proximity and view alignment
        float alignment = 1.0f;
        if (hasForward && candidate.distanceMeters > 0.05f) {
            const Vec3 toTarget = (target->position - actor->position).normalized();
            // dot in [-1, 1] mapped to [0.25, 1.25] so targets in front win, while very close targets behind remain reachable
            alignment = 0.75f + 0.5f * forward.dot(toTarget);
        }
        const float proximityFactor = 1.0f / (1.0f + candidate.distanceMeters);
        candidate.focusScore = proximityFactor * alignment;

        candidates.push_back(std::move(candidate));
    }

    std::sort(candidates.begin(), candidates.end(), [](const ContextualCandidate& a, const ContextualCandidate& b) {
        if (std::abs(a.focusScore - b.focusScore) > 1e-4f) {
            return a.focusScore > b.focusScore;
        }
        return a.targetId < b.targetId;
    });

    return candidates;
}

} // namespace nexus::core
