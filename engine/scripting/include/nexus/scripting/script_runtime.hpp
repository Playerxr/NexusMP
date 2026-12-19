#pragma once

#include "nexus/core/element_tree.hpp"
#include "nexus/core/event_bus.hpp"
#include "nexus/core/permissions.hpp"
#include "nexus/core/types.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct lua_State;
struct lua_Debug;

namespace nexus::scripting {

struct ScriptCallResult {
    bool allowed{false};
    std::string message{};
    std::string visualFeedback{};
};

using ChatOutputSink = std::function<void(
    core::EntityId targetOrRoot,
    const std::string& text,
    std::uint8_t r,
    std::uint8_t g,
    std::uint8_t b)>;

using RemoteEventSink = std::function<void(
    const std::string& eventName,
    core::EntityId sourceId,
    core::EntityId targetOrRoot,
    const std::string& arg)>;

/**
 * Sandboxed Lua 5.4 Virtual Machine exposing BOTH NexusMP APIs (`nexus.*`) AND
 * clean-room MTA-Blue style global scripting APIs (`addEvent`, `addEventHandler`,
 * `addCommandHandler`, `createVehicle`, `createMarker`, `setElementData`,
 * `getElementData`, `outputChatBox`, `triggerServerEvent`, `triggerClientEvent`, etc.).
 */
class ScriptRuntime {
public:
    ScriptRuntime(
        std::string resourceName,
        bool isServerSide,
        core::ElementTree& world,
        core::PermissionEngine& permissions,
        core::EventBus& eventBus,
        ChatOutputSink chatSink = {},
        RemoteEventSink remoteEventSink = {},
        int maxInstructionsPerCall = 100000);

    ~ScriptRuntime();

    ScriptRuntime(const ScriptRuntime&) = delete;
    ScriptRuntime& operator=(const ScriptRuntime&) = delete;

    core::Status executeFile(const std::string& scriptPath);
    core::Status executeCode(const std::string& luaCode, const std::string& chunkName = "chunk");

    core::Result<ScriptCallResult> callActionFunction(
        const std::string& functionName,
        core::EntityId actorId,
        core::EntityId targetId);

    bool hasFunction(const std::string& functionName) const;
    const std::string& resourceName() const noexcept { return resourceName_; }

private:
    void openSandboxedLibs();
    void registerNexusBindings();
    void registerMtaCompatGlobals();
    void armInstructionQuota();

    static void instructionQuotaHook(lua_State* L, lua_Debug* ar);

    // Core Nexus & MTA Lua C callbacks
    static ScriptRuntime* getSelf(lua_State* L);
    static int luaLog(lua_State* L);
    static int luaGetState(lua_State* L);
    static int luaSetState(lua_State* L);
    static int luaGetPosition(lua_State* L);
    static int luaSetPosition(lua_State* L);
    static int luaGetOwner(lua_State* L);
    static int luaSetOwner(lua_State* L);
    static int luaHasPermission(lua_State* L);
    static int luaEmitEvent(lua_State* L);
    static int luaOnEvent(lua_State* L);

    // MTA-Blue style global functions
    static int luaAddEvent(lua_State* L);
    static int luaAddEventHandler(lua_State* L);
    static int luaAddCommandHandler(lua_State* L);
    static int luaTriggerServerEvent(lua_State* L);
    static int luaTriggerClientEvent(lua_State* L);
    static int luaOutputChatBox(lua_State* L);
    static int luaCreateVehicle(lua_State* L);
    static int luaCreateObject(lua_State* L);
    static int luaCreateMarker(lua_State* L);
    static int luaDestroyElement(lua_State* L);
    static int luaGetElementType(lua_State* L);
    static int luaGetPlayerName(lua_State* L);
    static int luaGetElementsByType(lua_State* L);

    std::string resourceName_;
    bool isServerSide_{true};
    core::ElementTree& world_;
    core::PermissionEngine& permissions_;
    core::EventBus& eventBus_;
    ChatOutputSink chatSink_{};
    RemoteEventSink remoteEventSink_{};
    int maxInstructionsPerCall_{100000};
    lua_State* L_{nullptr};
    std::vector<int> luaCallbackRefs_{};
};

} // namespace nexus::scripting
