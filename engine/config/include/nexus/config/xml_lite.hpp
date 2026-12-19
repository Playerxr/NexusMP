#pragma once

#include "nexus/core/types.hpp"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace nexus::config {

/**
 * Lightweight, dependency-free XML DOM parser tailored for MTA-style
 * meta.xml, acl.xml, and mtaserver.conf configuration files.
 */
struct XmlNode {
    std::string tag{};
    std::map<std::string, std::string> attributes{};
    std::string text{};
    std::vector<XmlNode> children{};

    std::string attr(const std::string& key, const std::string& fallback = "") const {
        const auto it = attributes.find(key);
        return (it != attributes.end()) ? it->second : fallback;
    }

    std::vector<const XmlNode*> findChildren(const std::string& childTag) const {
        std::vector<const XmlNode*> out;
        for (const auto& c : children) {
            if (c.tag == childTag) out.push_back(&c);
        }
        return out;
    }

    static core::Result<XmlNode> parse(std::string_view xmlText);
    static core::Result<XmlNode> parseFile(const std::string& filePath);
};

} // namespace nexus::config
