#pragma once

#include "nexus/config/server_profile.hpp"
#include "nexus/core/element_tree.hpp"
#include "nexus/core/event_bus.hpp"
#include "nexus/core/permissions.hpp"
#include "nexus/core/types.hpp"
#include "nexus/scripting/script_runtime.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace nexus::scripting {

enum class ResourceState : std::uint8_t {
    Unloaded = 0,
    Loaded   = 1,
    Running  = 2,
    Failed   = 3
};

struct ResourceManifest {
    std::string name{};
    std::string version{"1.0.0"};
    std::string description{};
    bool loadedFromMetaXml{false};
    std::vector<std::string> dependencies{};
    std::vector<std::string> serverScripts{};
    std::vector<std::string> clientScripts{};
    std::string directoryPath{};
    std::string computedSha256{};
};

/**
 * Modular Resource & Plugin Manager supporting BOTH MTA-Blue `meta.xml` manifests
 * AND `resource.json` manifests, with SHA-256 verification, dependency boot,
 * command execution (`/cmd`), and isolated Lua 5.4 sandboxes.
 */
class ResourceManager {
public:
    ResourceManager(
        bool isServerSide,
        core::ElementTree& world,
        core::PermissionEngine& permissions,
        core::EventBus& eventBus);

    void setRootDirectory(std::string resourcesDir) { resourcesDir_ = std::move(resourcesDir); }
    void setChatOutputSink(ChatOutputSink sink) { chatSink_ = std::move(sink); }
    void setRemoteEventSink(RemoteEventSink sink) { remoteEventSink_ = std::move(sink); }

    core::Status discoverResource(const std::string& resourceName);
    core::Status startForProfile(const config::ServerProfile& profile, bool enforceSha256 = false);

    core::Status startResource(const std::string& resourceName);
    core::Status stopResource(const std::string& resourceName);
    core::Status restartResource(const std::string& resourceName);
    void stopAll();

    ResourceState getResourceState(const std::string& resourceName) const;
    std::string getResourceHash(const std::string& resourceName) const;

    /**
     * Executes an MTA-style slash command (e.g. "veh gt", "tp 0 12") registered via addCommandHandler.
     */
    bool executeCommand(core::EntityId playerId, const std::string& commandLine);

    core::Result<ScriptCallResult> dispatchServerFunction(
        const std::string& qualifiedFunction,
        core::EntityId actorId,
        core::EntityId targetId);

private:
    struct ManagedResource {
        ResourceManifest manifest{};
        ResourceState state{ResourceState::Unloaded};
        std::unique_ptr<ScriptRuntime> runtime{};
    };

    static std::string computeResourceDigest(const ResourceManifest& manifest);

    bool isServerSide_{true};
    std::string resourcesDir_{"resources"};
    core::ElementTree& world_;
    core::PermissionEngine& permissions_;
    core::EventBus& eventBus_;
    ChatOutputSink chatSink_{};
    RemoteEventSink remoteEventSink_{};
    std::unordered_map<std::string, ManagedResource> resources_{};
};

} // namespace nexus::scripting
