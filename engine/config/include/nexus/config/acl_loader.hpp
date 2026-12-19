#pragma once

#include "nexus/core/permissions.hpp"
#include "nexus/core/types.hpp"

#include <string>

namespace nexus::config {

/**
 * Loads MTA-compatible acl.xml (<acl>, <group>, <right name="..." access="true|false"/>)
 * directly into the NexusMP PermissionEngine RBAC subsystem.
 */
class AclLoader {
public:
    static core::Status mergeFromXmlFile(const std::string& aclXmlPath, core::PermissionEngine& permissions);
    static core::Status mergeFromXmlString(const std::string& xmlContent, core::PermissionEngine& permissions);
};

} // namespace nexus::config
