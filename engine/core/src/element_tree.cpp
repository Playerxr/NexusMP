#include "nexus/core/element_tree.hpp"

#include <algorithm>
#include <cmath>

namespace nexus::core {

ElementTree::ElementTree() {
    clear();
}

void ElementTree::clear() {
    elements_.clear();
    nextId_ = 100;
    Element root{};
    root.id = rootId_;
    root.type = EntityType::Zone;
    root.tag = "root";
    root.displayName = "WorldRoot";
    elements_.emplace(rootId_, std::move(root));
}

EntityId ElementTree::createElement(
    EntityType type,
    std::string tag,
    std::string displayName,
    const Vec3& position,
    EntityId parentId) {
    const EntityId actualParent = (parentId == kInvalidEntityId || elements_.find(parentId) == elements_.end())
                                      ? rootId_
                                      : parentId;

    const EntityId id = nextId_++;
    Element elem{};
    elem.id = id;
    elem.type = type;
    elem.parentId = actualParent;
    elem.tag = std::move(tag);
    elem.displayName = std::move(displayName);
    elem.position = position;

    elements_[id] = std::move(elem);
    elements_[actualParent].children.push_back(id);
    return id;
}

bool ElementTree::upsertElement(Element element) {
    if (element.id == kInvalidEntityId || element.id == rootId_) {
        return false;
    }
    if (element.parentId == kInvalidEntityId || elements_.find(element.parentId) == elements_.end()) {
        element.parentId = rootId_;
    }
    const bool isNew = (elements_.find(element.id) == elements_.end());
    if (element.id >= nextId_) {
        nextId_ = element.id + 1;
    }
    const EntityId parent = element.parentId;
    const EntityId id = element.id;
    elements_[id] = std::move(element);
    if (isNew) {
        auto& siblings = elements_[parent].children;
        if (std::find(siblings.begin(), siblings.end(), id) == siblings.end()) {
            siblings.push_back(id);
        }
    }
    return true;
}

bool ElementTree::destroyElement(EntityId id) {
    if (id == kInvalidEntityId || id == rootId_) {
        return false;
    }
    auto it = elements_.find(id);
    if (it == elements_.end()) {
        return false;
    }

    // Recursively destroy children first
    const std::vector<EntityId> childrenCopy = it->second.children;
    for (EntityId childId : childrenCopy) {
        destroyElement(childId);
    }

    // Unlink from parent
    auto parentIt = elements_.find(it->second.parentId);
    if (parentIt != elements_.end()) {
        auto& vec = parentIt->second.children;
        vec.erase(std::remove(vec.begin(), vec.end(), id), vec.end());
    }

    elements_.erase(id);
    return true;
}

Element* ElementTree::find(EntityId id) noexcept {
    auto it = elements_.find(id);
    return (it != elements_.end()) ? &it->second : nullptr;
}

const Element* ElementTree::find(EntityId id) const noexcept {
    auto it = elements_.find(id);
    return (it != elements_.end()) ? &it->second : nullptr;
}

bool ElementTree::setPosition(EntityId id, const Vec3& pos, const Vec3& vel) noexcept {
    auto* elem = find(id);
    if (!elem) return false;
    elem->position = pos;
    elem->velocity = vel;
    return true;
}

bool ElementTree::setForward(EntityId id, const Vec3& forwardDir) noexcept {
    auto* elem = find(id);
    if (!elem) return false;
    const Vec3 norm = forwardDir.normalized();
    if (norm.lengthSquared() > 0.0f) {
        elem->forward = norm;
    }
    return true;
}

bool ElementTree::setOwner(EntityId id, EntityId ownerEntityId) noexcept {
    auto* elem = find(id);
    if (!elem) return false;
    elem->ownerId = ownerEntityId;
    return true;
}

bool ElementTree::setState(EntityId id, const std::string& key, const std::string& value) {
    auto* elem = find(id);
    if (!elem) return false;
    elem->states[key] = value;
    return true;
}

std::vector<const Element*> ElementTree::queryRadius(
    const Vec3& center,
    float radiusMeters,
    EntityId excludeId) const {
    const float r2 = radiusMeters * radiusMeters;
    std::vector<const Element*> hits;
    for (const auto& [id, elem] : elements_) {
        if (id == rootId_ || id == excludeId) {
            continue;
        }
        const float d2 = (elem.position - center).lengthSquared();
        if (d2 <= r2) {
            hits.push_back(&elem);
        }
    }
    std::sort(hits.begin(), hits.end(), [&](const Element* a, const Element* b) {
        const float da = (a->position - center).lengthSquared();
        const float db = (b->position - center).lengthSquared();
        if (std::abs(da - db) > 1e-4f) return da < db;
        return a->id < b->id;
    });
    return hits;
}

std::vector<Element> ElementTree::snapshotAll() const {
    std::vector<Element> out;
    out.reserve(elements_.size());
    for (const auto& [id, elem] : elements_) {
        if (id == rootId_) continue;
        out.push_back(elem);
    }
    std::sort(out.begin(), out.end(), [](const Element& a, const Element& b) {
        return a.id < b.id;
    });
    return out;
}

} // namespace nexus::core
