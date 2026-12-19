#include "nexus/scripting/resource_manager.hpp"
#include "nexus/config/json.hpp"
#include "nexus/config/xml_lite.hpp"
#include "nexus/core/logger.hpp"
#include "nexus/core/sha256.hpp"

#include <fstream>
#include <sstream>

namespace nexus::scripting {

ResourceManager::ResourceManager(
    bool isServerSide,
    core::ElementTree& world,
    core::PermissionEngine& permissions,
    core::EventBus& eventBus)
    : isServerSide_(isServerSide),
      world_(world),
      permissions_(permissions),
      eventBus_(eventBus) {}

std::string ResourceManager::computeResourceDigest(const ResourceManifest& manifest) {
    core::Sha256 sha;
    sha.update(manifest.name + ":" + manifest.version + "\n");
    auto feedFiles = [&](const std::vector<std::string>& files) {
        for (const auto& rel : files) {
            bool ok = false;
            const std::string fileHash = core::Sha256::hashFileHex(manifest.directoryPath + "/" + rel, &ok);
            sha.update(rel + "=" + (ok ? fileHash : "MISSING") + "\n");
        }
    };
    feedFiles(manifest.serverScripts);
    feedFiles(manifest.clientScripts);
    const auto digest = sha.finalize();
    return core::Sha256::hashHex(digest.data(), digest.size());
}

core::Status ResourceManager::discoverResource(const std::string& resourceName) {
    const std::string dir = resourcesDir_ + "/" + resourceName;
    const std::string metaXmlPath = dir + "/meta.xml";
    const std::string jsonPath = dir + "/resource.json";

    ResourceManifest m{};
    m.name = resourceName;
    m.directoryPath = dir;

    std::ifstream xmlCheck(metaXmlPath);
    if (xmlCheck.good()) {
        xmlCheck.close();
        auto xmlRes = config::XmlNode::parseFile(metaXmlPath);
        if (!xmlRes.ok) {
            return core::Status::failure("Failed to parse meta.xml '" + metaXmlPath + "': " + xmlRes.error);
        }
        const auto& root = xmlRes.value;
        if (root.tag != "meta") {
            return core::Status::failure("Invalid root tag in meta.xml (expected <meta>)");
        }
        m.loadedFromMetaXml = true;
        for (const auto* info : root.findChildren("info")) {
            m.version = info->attr("version", m.version);
            m.description = info->attr("description", info->attr("name", m.description));
        }
        for (const auto* inc : root.findChildren("include")) {
            const std::string dep = inc->attr("resource");
            if (!dep.empty()) m.dependencies.push_back(dep);
        }
        for (const auto* sc : root.findChildren("script")) {
            const std::string src = sc->attr("src");
            const std::string type = sc->attr("type", "server");
            if (src.empty()) continue;
            if (type == "server" || type == "shared") {
                m.serverScripts.push_back(src);
            }
            if (type == "client" || type == "shared") {
                m.clientScripts.push_back(src);
            }
        }
    } else {
        auto parsed = config::JsonValue::parseFile(jsonPath);
        if (!parsed.ok) {
            return core::Status::failure("No meta.xml or valid resource.json found in '" + dir + "': " + parsed.error);
        }
        const auto& root = parsed.value;
        m.name = root.get("name").asStringOr(resourceName);
        m.version = root.get("version").asStringOr("1.0.0");
        m.description = root.get("description").asStringOr("");
        for (const auto& d : root.get("dependencies").asArray()) {
            m.dependencies.push_back(d.asString());
        }
        for (const auto& s : root.get("server_scripts").asArray()) {
            m.serverScripts.push_back(s.asString());
        }
        for (const auto& c : root.get("client_scripts").asArray()) {
            m.clientScripts.push_back(c.asString());
        }
    }

    m.computedSha256 = computeResourceDigest(m);

    ManagedResource& slot = resources_[m.name];
    if (slot.state == ResourceState::Running) {
        stopResource(m.name);
    }
    slot.manifest = std::move(m);
    slot.state = ResourceState::Loaded;
    return core::Status::success();
}

core::Status ResourceManager::startForProfile(const config::ServerProfile& profile, bool enforceSha256) {
    stopAll();
    for (const auto& allowed : profile.allowedResources) {
        auto disc = discoverResource(allowed.name);
        if (!disc.ok) {
            if (allowed.required) return disc;
            core::Logger::warn("ResourceManager", "Optional resource missing: " + allowed.name);
            continue;
        }
        const auto& manifest = resources_[allowed.name].manifest;
        if ((enforceSha256 || !allowed.sha256.empty()) && manifest.computedSha256 != allowed.sha256) {
            resources_[allowed.name].state = ResourceState::Failed;
            return core::Status::failure(
                "SHA-256 mismatch for resource '" + allowed.name +
                "' (expected " + allowed.sha256 + ", got " + manifest.computedSha256 + ")");
        }
    }

    for (const auto& allowed : profile.allowedResources) {
        if (resources_.find(allowed.name) == resources_.end()) continue;
        auto st = startResource(allowed.name);
        if (!st.ok && allowed.required) {
            return st;
        }
    }
    return core::Status::success();
}

core::Status ResourceManager::startResource(const std::string& resourceName) {
    auto it = resources_.find(resourceName);
    if (it == resources_.end()) {
        auto disc = discoverResource(resourceName);
        if (!disc.ok) return disc;
        it = resources_.find(resourceName);
    }

    ManagedResource& res = it->second;
    if (res.state == ResourceState::Running) {
        return core::Status::success();
    }

    for (const auto& dep : res.manifest.dependencies) {
        if (getResourceState(dep) != ResourceState::Running) {
            auto depStatus = startResource(dep);
            if (!depStatus.ok) {
                res.state = ResourceState::Failed;
                return core::Status::failure(
                    "Dependency '" + dep + "' failed for resource '" + resourceName + "': " + depStatus.error);
            }
        }
    }

    auto vm = std::make_unique<ScriptRuntime>(
        resourceName, isServerSide_, world_, permissions_, eventBus_, chatSink_, remoteEventSink_);
    const auto& scriptList = isServerSide_ ? res.manifest.serverScripts : res.manifest.clientScripts;

    for (const auto& relPath : scriptList) {
        if (relPath.find("..") != std::string::npos) {
            res.state = ResourceState::Failed;
            return core::Status::failure("Blocked path traversal in script path: " + relPath);
        }
        const std::string fullPath = res.manifest.directoryPath + "/" + relPath;
        auto execStatus = vm->executeFile(fullPath);
        if (!execStatus.ok) {
            res.state = ResourceState::Failed;
            return core::Status::failure(
                "Lua error in '" + resourceName + "/" + relPath + "': " + execStatus.error);
        }
    }

    res.runtime = std::move(vm);
    res.state = ResourceState::Running;

    // Emit MTA-standard onResourceStart event so scripts can spawn markers/vehicles cleanly
    core::EventPayload startEv{};
    startEv.name = "onResourceStart";
    startEv.sourceEntity = world_.rootId();
    startEv.args["detail"] = resourceName;
    eventBus_.emit(startEv);

    return core::Status::success();
}

core::Status ResourceManager::stopResource(const std::string& resourceName) {
    auto it = resources_.find(resourceName);
    if (it == resources_.end()) {
        return core::Status::failure("Unknown resource: " + resourceName);
    }
    it->second.runtime.reset();
    it->second.state = ResourceState::Loaded;
    return core::Status::success();
}

core::Status ResourceManager::restartResource(const std::string& resourceName) {
    auto stopSt = stopResource(resourceName);
    if (!stopSt.ok) return stopSt;
    auto discSt = discoverResource(resourceName);
    if (!discSt.ok) return discSt;
    return startResource(resourceName);
}

void ResourceManager::stopAll() {
    for (auto& [name, res] : resources_) {
        res.runtime.reset();
        if (res.state == ResourceState::Running) {
            res.state = ResourceState::Loaded;
        }
    }
}

ResourceState ResourceManager::getResourceState(const std::string& resourceName) const {
    const auto it = resources_.find(resourceName);
    return (it != resources_.end()) ? it->second.state : ResourceState::Unloaded;
}

std::string ResourceManager::getResourceHash(const std::string& resourceName) const {
    const auto it = resources_.find(resourceName);
    return (it != resources_.end()) ? it->second.manifest.computedSha256 : std::string{};
}

bool ResourceManager::executeCommand(core::EntityId playerId, const std::string& commandLine) {
    std::string trimmed = commandLine;
    while (!trimmed.empty() && (trimmed.front() == '/' || trimmed.front() == ' ')) {
        trimmed.erase(trimmed.begin());
    }
    if (trimmed.empty()) return false;

    const auto spacePos = trimmed.find(' ');
    const std::string cmd = (spacePos == std::string::npos) ? trimmed : trimmed.substr(0, spacePos);
    const std::string args = (spacePos == std::string::npos) ? "" : trimmed.substr(spacePos + 1);

    core::EventPayload ev{};
    ev.name = "cmd:" + cmd;
    ev.sourceEntity = playerId;
    ev.args["args"] = args;
    return eventBus_.emit(ev);
}

core::Result<ScriptCallResult> ResourceManager::dispatchServerFunction(
    const std::string& qualifiedFunction,
    core::EntityId actorId,
    core::EntityId targetId) {
    const auto colon = qualifiedFunction.find(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= qualifiedFunction.size()) {
        return core::Result<ScriptCallResult>::failure(
            "Invalid server_function format (expected 'resource:fn'): " + qualifiedFunction);
    }
    const std::string resName = qualifiedFunction.substr(0, colon);
    const std::string fnName = qualifiedFunction.substr(colon + 1);

    const auto it = resources_.find(resName);
    if (it == resources_.end() || it->second.state != ResourceState::Running || !it->second.runtime) {
        return core::Result<ScriptCallResult>::failure("Target resource is not running: " + resName);
    }
    return it->second.runtime->callActionFunction(fnName, actorId, targetId);
}

} // namespace nexus::scripting
