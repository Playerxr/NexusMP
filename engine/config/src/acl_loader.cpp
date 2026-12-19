#include "nexus/config/acl_loader.hpp"
#include "nexus/config/xml_lite.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_map>
#include <vector>

namespace nexus::config {

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

} // namespace

core::Status AclLoader::mergeFromXmlFile(const std::string& aclXmlPath, core::PermissionEngine& permissions) {
    auto parsed = XmlNode::parseFile(aclXmlPath);
    if (!parsed.ok) {
        return core::Status::failure("Failed to parse acl.xml: " + parsed.error);
    }
    const auto& root = parsed.value;
    if (root.tag != "acl") {
        return core::Status::failure("Expected root <acl> tag in " + aclXmlPath);
    }

    // 1. Parse all <acl name="..."> right lists
    struct AclRights {
        std::vector<std::string> allow{};
        std::vector<std::string> deny{};
    };
    std::unordered_map<std::string, AclRights> aclLists;

    for (const auto* aclNode : root.findChildren("acl")) {
        const std::string aclName = aclNode->attr("name");
        if (aclName.empty()) continue;
        AclRights rights{};
        for (const auto* rNode : aclNode->findChildren("right")) {
            const std::string rightName = rNode->attr("name");
            const std::string access = toLower(rNode->attr("access", "false"));
            if (rightName.empty()) continue;
            if (access == "true" || access == "1") {
                rights.allow.push_back(rightName);
            } else {
                rights.deny.push_back(rightName);
            }
        }
        aclLists[aclName] = std::move(rights);
    }

    // 2. Parse <group name="..."> entries and map into PermissionEngine roles
    for (const auto* groupNode : root.findChildren("group")) {
        const std::string groupName = toLower(groupNode->attr("name"));
        if (groupName.empty()) continue;

        core::RoleDefinition role{};
        role.name = groupName;
        for (const auto* refAcl : groupNode->findChildren("acl")) {
            const std::string aclName = refAcl->attr("name");
            const auto it = aclLists.find(aclName);
            if (it == aclLists.end()) continue;
            // Later ACL entries in a group override earlier denies (MTA ACL evaluation order)
            for (const auto& al : it->second.allow) {
                if (al == "*") {
                    role.denyPermissions.clear();
                } else {
                    role.denyPermissions.erase(
                        std::remove(role.denyPermissions.begin(), role.denyPermissions.end(), al),
                        role.denyPermissions.end());
                }
                role.allowPermissions.push_back(al);
            }
            for (const auto& dn : it->second.deny) {
                role.denyPermissions.push_back(dn);
            }
        }
        permissions.defineRole(std::move(role));
    }

    return core::Status::success();
}

core::Status AclLoader::mergeFromXmlString(const std::string& xmlContent, core::PermissionEngine& permissions) {
    auto parsed = XmlNode::parse(xmlContent);
    if (!parsed.ok) {
        return core::Status::failure("Failed to parse ACL XML: " + parsed.error);
    }
    const auto& root = parsed.value;
    if (root.tag != "acl") {
        return core::Status::failure("Expected root <acl> tag");
    }

    struct AclRights {
        std::vector<std::string> allow{};
        std::vector<std::string> deny{};
    };
    std::unordered_map<std::string, AclRights> aclLists;

    for (const auto* aclNode : root.findChildren("acl")) {
        const std::string aclName = aclNode->attr("name");
        if (aclName.empty()) continue;
        AclRights rights{};
        for (const auto* rNode : aclNode->findChildren("right")) {
            const std::string rightName = rNode->attr("name");
            const std::string access = toLower(rNode->attr("access", "false"));
            if (rightName.empty()) continue;
            if (access == "true" || access == "1") {
                rights.allow.push_back(rightName);
            } else {
                rights.deny.push_back(rightName);
            }
        }
        aclLists[aclName] = std::move(rights);
    }

    for (const auto* groupNode : root.findChildren("group")) {
        const std::string groupName = toLower(groupNode->attr("name"));
        if (groupName.empty()) continue;
        core::RoleDefinition role{};
        role.name = groupName;
        for (const auto* refAcl : groupNode->findChildren("acl")) {
            const auto it = aclLists.find(refAcl->attr("name"));
            if (it == aclLists.end()) continue;
            role.allowPermissions.insert(role.allowPermissions.end(), it->second.allow.begin(), it->second.allow.end());
            role.denyPermissions.insert(role.denyPermissions.end(), it->second.deny.begin(), it->second.deny.end());
        }
        permissions.defineRole(std::move(role));
    }
    return core::Status::success();
}

} // namespace nexus::config
