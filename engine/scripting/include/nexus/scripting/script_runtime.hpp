#pragma once

#include "nexus/core/element_tree.hpp"
#include "nexus/core/event_bus.hpp"
#include "nexus/core/permissions.hpp"
#include "nexus/core/types.hpp"

#include <cstdint>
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

/**
 * Sandboxed Lua 5.4 Virtual Machine bound to a single modular Resource.
 * Security controls:
 *  - No io, os, debug, package, loadfile, or dofile globals
 *  - Strict CPU instruction quota via lua_sethook (prevents infinite loops / DoS)
 *  - Scoped EventBus subscriptions automatically cleaned up on VM teardown
 */
class ScriptRuntime {
public:
    ScriptRuntime(
        std::string resourceName,
        bool isServerSide,
        core::ElementTree& world,
        core::PermissionEngine& permissions,
        core::EventBus& eventBus,
        int maxInstructionsPerCall = 100000);

    ~ScriptRuntime();

    ScriptRuntime(const ScriptRuntime&) = delete;
    ScriptRuntime& operator=(const ScriptRuntime&) = delete;

    core::Status executeFile(const std::string& scriptPath);
    core::Status executeCode(const std::string& luaCode, const std::string& chunkName = "chunk");

    /**
     * Invokes a global exported Lua function:
     *   function fnName(actorId, targetId) -> returns boolean_ok, message_str, optional_feedback_str
     */
    core::Result<ScriptCallResult> callActionFunction(
        const std::string& functionName,
        core::EntityId actorId,
        core::EntityId targetId);

    bool hasFunction(const std::string& functionName) const;
    const std::string& resourceName() const noexcept { return resourceName_; }

private:
    void openSandboxedLibs();
    void registerNexusBindings();
    void armInstructionQuota();

    static void instructionQuotaHook(lua_State* L, lua_Debug* ar);

    // Lua C callbacks
    static ScriptRuntime* getSelf(lua_State* L);
    static int luaLog(lua_State* L);
    static int luaGetState(lua_State* L);
    static int luaSetState(lua_State* L);
    static int luaGetPosition(lua_State* L);
    static int luaGetOwner(lua_State* L);
    static int luaHasPermission(lua_State* L);
    static int luaEmitEvent(lua_State* L);
    static int luaOnEvent(lua_State* L);

    std::string resourceName_;
    bool isServerSide_{true};
    core::ElementTree& world_;
    core::PermissionEngine& permissions_;
    core::EventBus& eventBus_;
    int maxInstructionsPerCall_{100000};
    lua_State* L_{nullptr};
    std::vector<int> luaCallbackRefs_{};
};

} // namespace nexus::scripting
