#include "nexus/core/permissions.hpp"

#include <algorithm>

namespace nexus::core {

void PermissionEngine::clear() {
    roles_.clear();
    entityRoles_.clear();
}

bool PermissionEngine::defineRole(RoleDefinition role) {
    if (role.name.empty()) {
        return false;
    }
    const std::string key = role.name;
    roles_[key] = std::move(role);
    return true;
}

bool PermissionEngine::assignEntityRole(EntityId entityId, const std::string& roleName) {
    if (entityId == kInvalidEntityId || roles_.find(roleName) == roles_.end()) {
        return false;
    }
    auto& list = entityRoles_[entityId];
    if (std::find(list.begin(), list.end(), roleName) == list.end()) {
        list.push_back(roleName);
    }
    return true;
}

bool PermissionEngine::revokeEntityRole(EntityId entityId, const std::string& roleName) {
    auto it = entityRoles_.find(entityId);
    if (it == entityRoles_.end()) {
        return false;
    }
    auto& list = it->second;
    const auto oldSize = list.size();
    list.erase(std::remove(list.begin(), list.end(), roleName), list.end());
    return list.size() != oldSize;
}

void PermissionEngine::setEntityRoles(EntityId entityId, const std::vector<std::string>& roles) {
    entityRoles_[entityId] = roles;
}

std::vector<std::string> PermissionEngine::getEntityRoles(EntityId entityId) const {
    const auto it = entityRoles_.find(entityId);
    return (it != entityRoles_.end()) ? it->second : std::vector<std::string>{};
}

bool PermissionEngine::matchesPattern(const std::string& pattern, const std::string& permission) noexcept {
    if (pattern == "*" || pattern == permission) {
        return true;
    }
    if (pattern.size() >= 2 && pattern.back() == '*' && pattern[pattern.size() - 2] == '.') {
        const std::string prefix = pattern.substr(0, pattern.size() - 1); // includes '.'
        if (permission.rfind(prefix, 0) == 0) {
            return true;
        }
    }
    return false;
}

bool PermissionEngine::evaluateRole(
    const std::string& roleName,
    const std::string& permission,
    std::unordered_set<std::string>& visited,
    bool& explicitlyDenied) const {
    if (!visited.insert(roleName).second) {
        return false; // cycle guard
    }
    const auto it = roles_.find(roleName);
    if (it == roles_.end()) {
        return false;
    }

    const RoleDefinition& role = it->second;
    for (const auto& deny : role.denyPermissions) {
        if (matchesPattern(deny, permission)) {
            explicitlyDenied = true;
            return false;
        }
    }

    bool allowed = false;
    for (const auto& allow : role.allowPermissions) {
        if (matchesPattern(allow, permission)) {
            allowed = true;
            break;
        }
    }

    for (const auto& parentRole : role.inherits) {
        const bool parentAllowed = evaluateRole(parentRole, permission, visited, explicitlyDenied);
        if (explicitlyDenied) {
            return false;
        }
        if (parentAllowed) {
            allowed = true;
        }
    }
    return allowed;
}

bool PermissionEngine::roleHasPermission(const std::string& roleName, const std::string& permission) const {
    if (permission.empty()) {
        return true;
    }
    std::unordered_set<std::string> visited;
    bool denied = false;
    const bool allowed = evaluateRole(roleName, permission, visited, denied);
    return !denied && allowed;
}

bool PermissionEngine::hasPermission(EntityId entityId, const std::string& permission) const {
    if (permission.empty()) {
        return true;
    }
    const auto it = entityRoles_.find(entityId);
    if (it == entityRoles_.end()) {
        return false;
    }

    bool anyAllowed = false;
    for (const auto& roleName : it->second) {
        std::unordered_set<std::string> visited;
        bool denied = false;
        const bool allowed = evaluateRole(roleName, permission, visited, denied);
        if (denied) {
            return false; // explicit deny overrides across assigned roles
        }
        if (allowed) {
            anyAllowed = true;
        }
    }
    return anyAllowed;
}

} // namespace nexus::core
