#pragma once

#include "nexus/core/types.hpp"

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace nexus::core {

struct RoleDefinition {
    std::string name{};
    std::vector<std::string> inherits{};
    std::vector<std::string> allowPermissions{}; // supports exact ("vehicle.enter") & prefix wildcard ("police.*")
    std::vector<std::string> denyPermissions{};  // explicit deny always wins over allow
};

/**
 * Granular RBAC / ACL Engine (inspired by MTA's ACL Manager, upgraded with hierarchical
 * inheritance, cycle protection, wildcard matching, and explicit deny overrides).
 */
class PermissionEngine {
public:
    void clear();

    bool defineRole(RoleDefinition role);
    bool assignEntityRole(EntityId entityId, const std::string& roleName);
    bool revokeEntityRole(EntityId entityId, const std::string& roleName);
    void setEntityRoles(EntityId entityId, const std::vector<std::string>& roles);

    std::vector<std::string> getEntityRoles(EntityId entityId) const;

    bool hasPermission(EntityId entityId, const std::string& permission) const;
    bool roleHasPermission(const std::string& roleName, const std::string& permission) const;

private:
    static bool matchesPattern(const std::string& pattern, const std::string& permission) noexcept;

    bool evaluateRole(
        const std::string& roleName,
        const std::string& permission,
        std::unordered_set<std::string>& visited,
        bool& explicitlyDenied) const;

    std::unordered_map<std::string, RoleDefinition> roles_{};
    std::unordered_map<EntityId, std::vector<std::string>> entityRoles_{};
};

} // namespace nexus::core
