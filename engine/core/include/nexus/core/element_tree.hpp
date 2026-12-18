#pragma once

#include "nexus/core/types.hpp"

#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace nexus::core {

/**
 * Hierarchical entity representation inspired by MTA's CElement concept,
 * rebuilt cleanly in modern C++20 with zero GTA-specific coupling.
 */
struct Element {
    EntityId id{kInvalidEntityId};
    EntityType type{EntityType::Unknown};
    EntityId parentId{kInvalidEntityId};
    std::string tag{};          // e.g. "police_cruiser", "bank_entrance", "citizen"
    std::string displayName{};  // e.g. "Interceptor V8", "Banque Centrale"
    Vec3 position{};
    Vec3 forward{0.0f, 1.0f, 0.0f};
    Vec3 velocity{};
    EntityId ownerId{kInvalidEntityId};
    std::unordered_map<std::string, std::string> states{}; // e.g. {"locked": "true", "door_open": "false", "role": "police"}
    std::vector<EntityId> children{};

    std::string getState(const std::string& key, const std::string& fallback = "") const {
        const auto it = states.find(key);
        return (it != states.end()) ? it->second : fallback;
    }

    bool hasStateValue(const std::string& key, const std::string& expected) const {
        const auto it = states.find(key);
        return (it != states.end()) && (it->second == expected);
    }
};

class ElementTree {
public:
    ElementTree();

    EntityId rootId() const noexcept { return rootId_; }

    EntityId createElement(
        EntityType type,
        std::string tag,
        std::string displayName,
        const Vec3& position,
        EntityId parentId = kInvalidEntityId);

    bool upsertElement(Element element);
    bool destroyElement(EntityId id);

    Element* find(EntityId id) noexcept;
    const Element* find(EntityId id) const noexcept;

    bool setPosition(EntityId id, const Vec3& pos, const Vec3& vel = {}) noexcept;
    bool setForward(EntityId id, const Vec3& forwardDir) noexcept;
    bool setOwner(EntityId id, EntityId ownerEntityId) noexcept;
    bool setState(EntityId id, const std::string& key, const std::string& value);

    std::vector<const Element*> queryRadius(
        const Vec3& center,
        float radiusMeters,
        EntityId excludeId = kInvalidEntityId) const;

    std::vector<Element> snapshotAll() const;
    std::size_t size() const noexcept { return elements_.size(); }
    void clear();

private:
    EntityId nextId_{100};
    EntityId rootId_{1};
    std::unordered_map<EntityId, Element> elements_{};
};

} // namespace nexus::core
