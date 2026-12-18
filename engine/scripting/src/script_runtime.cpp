#include "nexus/scripting/script_runtime.hpp"
#include "nexus/core/logger.hpp"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

namespace nexus::scripting {

namespace {
constexpr const char* kSelfRegistryKey = "nexus_script_runtime_self";
}

ScriptRuntime::ScriptRuntime(
    std::string resourceName,
    bool isServerSide,
    core::ElementTree& world,
    core::PermissionEngine& permissions,
    core::EventBus& eventBus,
    int maxInstructionsPerCall)
    : resourceName_(std::move(resourceName)),
      isServerSide_(isServerSide),
      world_(world),
      permissions_(permissions),
      eventBus_(eventBus),
      maxInstructionsPerCall_(maxInstructionsPerCall) {
    L_ = luaL_newstate();
    lua_pushlightuserdata(L_, this);
    lua_setfield(L_, LUA_REGISTRYINDEX, kSelfRegistryKey);

    openSandboxedLibs();
    registerNexusBindings();
}

ScriptRuntime::~ScriptRuntime() {
    eventBus_.unsubscribeOwner("res:" + resourceName_);
    if (L_) {
        for (int ref : luaCallbackRefs_) {
            luaL_unref(L_, LUA_REGISTRYINDEX, ref);
        }
        lua_close(L_);
        L_ = nullptr;
    }
}

void ScriptRuntime::openSandboxedLibs() {
    // Open strictly safe libraries only (NO io, os, package, debug)
    luaL_requiref(L_, LUA_GNAME, luaopen_base, 1);
    lua_pop(L_, 1);
    luaL_requiref(L_, LUA_TABLIBNAME, luaopen_table, 1);
    lua_pop(L_, 1);
    luaL_requiref(L_, LUA_STRLIBNAME, luaopen_string, 1);
    lua_pop(L_, 1);
    luaL_requiref(L_, LUA_MATHLIBNAME, luaopen_math, 1);
    lua_pop(L_, 1);
    luaL_requiref(L_, LUA_UTF8LIBNAME, luaopen_utf8, 1);
    lua_pop(L_, 1);

    // Strip filesystem / raw bytecode loading globals from base lib
    const char* forbiddenGlobals[] = {"dofile", "loadfile", "collectgarbage"};
    for (const char* name : forbiddenGlobals) {
        lua_pushnil(L_);
        lua_setglobal(L_, name);
    }
}

void ScriptRuntime::registerNexusBindings() {
    lua_newtable(L_);

    lua_pushcfunction(L_, &ScriptRuntime::luaLog);
    lua_setfield(L_, -2, "log");

    lua_pushcfunction(L_, &ScriptRuntime::luaGetState);
    lua_setfield(L_, -2, "getState");

    lua_pushcfunction(L_, &ScriptRuntime::luaSetState);
    lua_setfield(L_, -2, "setState");

    lua_pushcfunction(L_, &ScriptRuntime::luaGetPosition);
    lua_setfield(L_, -2, "getPosition");

    lua_pushcfunction(L_, &ScriptRuntime::luaGetOwner);
    lua_setfield(L_, -2, "getOwner");

    lua_pushcfunction(L_, &ScriptRuntime::luaHasPermission);
    lua_setfield(L_, -2, "hasPermission");

    lua_pushcfunction(L_, &ScriptRuntime::luaEmitEvent);
    lua_setfield(L_, -2, "emitEvent");

    lua_pushcfunction(L_, &ScriptRuntime::luaOnEvent);
    lua_setfield(L_, -2, "onEvent");

    lua_pushboolean(L_, isServerSide_ ? 1 : 0);
    lua_setfield(L_, -2, "isServer");

    lua_pushstring(L_, resourceName_.c_str());
    lua_setfield(L_, -2, "resourceName");

    lua_setglobal(L_, "nexus");
}

void ScriptRuntime::instructionQuotaHook(lua_State* L, lua_Debug* /*ar*/) {
    luaL_error(L, "Script exceeded maximum CPU instruction quota");
}

void ScriptRuntime::armInstructionQuota() {
    lua_sethook(L_, &ScriptRuntime::instructionQuotaHook, LUA_MASKCOUNT, maxInstructionsPerCall_);
}

ScriptRuntime* ScriptRuntime::getSelf(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, kSelfRegistryKey);
    auto* self = static_cast<ScriptRuntime*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return self;
}

core::Status ScriptRuntime::executeFile(const std::string& scriptPath) {
    if (luaL_loadfilex(L_, scriptPath.c_str(), "t") != LUA_OK) { // "t" = text chunks only, rejects binary bytecode injection!
        const std::string err = lua_tostring(L_, -1) ? lua_tostring(L_, -1) : "loadfile error";
        lua_pop(L_, 1);
        return core::Status::failure(err);
    }
    armInstructionQuota();
    if (lua_pcall(L_, 0, 0, 0) != LUA_OK) {
        const std::string err = lua_tostring(L_, -1) ? lua_tostring(L_, -1) : "runtime error";
        lua_pop(L_, 1);
        return core::Status::failure(err);
    }
    return core::Status::success();
}

core::Status ScriptRuntime::executeCode(const std::string& luaCode, const std::string& chunkName) {
    if (luaL_loadbufferx(L_, luaCode.data(), luaCode.size(), chunkName.c_str(), "t") != LUA_OK) {
        const std::string err = lua_tostring(L_, -1) ? lua_tostring(L_, -1) : "syntax error";
        lua_pop(L_, 1);
        return core::Status::failure(err);
    }
    armInstructionQuota();
    if (lua_pcall(L_, 0, 0, 0) != LUA_OK) {
        const std::string err = lua_tostring(L_, -1) ? lua_tostring(L_, -1) : "runtime error";
        lua_pop(L_, 1);
        return core::Status::failure(err);
    }
    return core::Status::success();
}

bool ScriptRuntime::hasFunction(const std::string& functionName) const {
    if (!L_) return false;
    lua_getglobal(L_, functionName.c_str());
    const bool isFn = lua_isfunction(L_, -1);
    lua_pop(L_, 1);
    return isFn;
}

core::Result<ScriptCallResult> ScriptRuntime::callActionFunction(
    const std::string& functionName,
    core::EntityId actorId,
    core::EntityId targetId) {
    lua_getglobal(L_, functionName.c_str());
    if (!lua_isfunction(L_, -1)) {
        lua_pop(L_, 1);
        return core::Result<ScriptCallResult>::failure(
            "Lua function '" + functionName + "' not found in resource '" + resourceName_ + "'");
    }

    lua_pushinteger(L_, static_cast<lua_Integer>(actorId));
    lua_pushinteger(L_, static_cast<lua_Integer>(targetId));

    armInstructionQuota();
    if (lua_pcall(L_, 2, 3, 0) != LUA_OK) {
        const std::string err = lua_tostring(L_, -1) ? lua_tostring(L_, -1) : "pcall error";
        lua_pop(L_, 1);
        return core::Result<ScriptCallResult>::failure(err);
    }

    ScriptCallResult res{};
    res.allowed = lua_toboolean(L_, -3) != 0;
    if (lua_isstring(L_, -2)) {
        res.message = lua_tostring(L_, -2);
    }
    if (lua_isstring(L_, -1)) {
        res.visualFeedback = lua_tostring(L_, -1);
    }
    lua_pop(L_, 3);
    return core::Result<ScriptCallResult>::success(std::move(res));
}

int ScriptRuntime::luaLog(lua_State* L) {
    auto* self = getSelf(L);
    const char* msg = luaL_checkstring(L, 1);
    core::Logger::info("Lua:" + self->resourceName_, msg);
    return 0;
}

int ScriptRuntime::luaGetState(lua_State* L) {
    auto* self = getSelf(L);
    const auto id = static_cast<core::EntityId>(luaL_checkinteger(L, 1));
    const char* key = luaL_checkstring(L, 2);
    const auto* elem = self->world_.find(id);
    if (!elem) {
        lua_pushnil(L);
        return 1;
    }
    const std::string val = elem->getState(key, "");
    lua_pushlstring(L, val.data(), val.size());
    return 1;
}

int ScriptRuntime::luaSetState(lua_State* L) {
    auto* self = getSelf(L);
    if (!self->isServerSide_) {
        return luaL_error(L, "nexus.setState is restricted to authoritative server scripts");
    }
    const auto id = static_cast<core::EntityId>(luaL_checkinteger(L, 1));
    const char* key = luaL_checkstring(L, 2);
    const char* val = luaL_checkstring(L, 3);
    const bool ok = self->world_.setState(id, key, val);
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int ScriptRuntime::luaGetPosition(lua_State* L) {
    auto* self = getSelf(L);
    const auto id = static_cast<core::EntityId>(luaL_checkinteger(L, 1));
    const auto* elem = self->world_.find(id);
    if (!elem) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushnumber(L, elem->position.x);
    lua_pushnumber(L, elem->position.y);
    lua_pushnumber(L, elem->position.z);
    return 3;
}

int ScriptRuntime::luaGetOwner(lua_State* L) {
    auto* self = getSelf(L);
    const auto id = static_cast<core::EntityId>(luaL_checkinteger(L, 1));
    const auto* elem = self->world_.find(id);
    lua_pushinteger(L, elem ? static_cast<lua_Integer>(elem->ownerId) : 0);
    return 1;
}

int ScriptRuntime::luaHasPermission(lua_State* L) {
    auto* self = getSelf(L);
    const auto id = static_cast<core::EntityId>(luaL_checkinteger(L, 1));
    const char* perm = luaL_checkstring(L, 2);
    lua_pushboolean(L, self->permissions_.hasPermission(id, perm) ? 1 : 0);
    return 1;
}

int ScriptRuntime::luaEmitEvent(lua_State* L) {
    auto* self = getSelf(L);
    const char* eventName = luaL_checkstring(L, 1);
    const auto srcId = static_cast<core::EntityId>(luaL_optinteger(L, 2, 0));
    const auto dstId = static_cast<core::EntityId>(luaL_optinteger(L, 3, 0));
    const char* detail = luaL_optstring(L, 4, "");

    core::EventPayload ev{};
    ev.name = eventName;
    ev.sourceEntity = srcId;
    ev.targetEntity = dstId;
    ev.args["detail"] = detail;
    ev.args["resource"] = self->resourceName_;
    const bool ok = self->eventBus_.emit(ev);
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int ScriptRuntime::luaOnEvent(lua_State* L) {
    auto* self = getSelf(L);
    const std::string eventName = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);

    lua_pushvalue(L, 2);
    const int fnRef = luaL_ref(L, LUA_REGISTRYINDEX);
    self->luaCallbackRefs_.push_back(fnRef);

    self->eventBus_.subscribe(
        eventName,
        [self, fnRef](core::EventPayload& ev) {
            if (!self->L_) return;
            lua_rawgeti(self->L_, LUA_REGISTRYINDEX, fnRef);
            if (!lua_isfunction(self->L_, -1)) {
                lua_pop(self->L_, 1);
                return;
            }
            lua_pushinteger(self->L_, static_cast<lua_Integer>(ev.sourceEntity));
            lua_pushinteger(self->L_, static_cast<lua_Integer>(ev.targetEntity));
            const std::string detail = ev.getArg("detail", "");
            lua_pushlstring(self->L_, detail.data(), detail.size());
            self->armInstructionQuota();
            if (lua_pcall(self->L_, 3, 1, 0) != LUA_OK) {
                const std::string err = lua_tostring(self->L_, -1) ? lua_tostring(self->L_, -1) : "callback error";
                core::Logger::error("Lua:" + self->resourceName_, "Event handler error: " + err);
                lua_pop(self->L_, 1);
                return;
            }
            if (lua_isboolean(self->L_, -1) && !lua_toboolean(self->L_, -1)) {
                ev.cancelled = true;
            }
            lua_pop(self->L_, 1);
        },
        "res:" + self->resourceName_);
    return 0;
}

} // namespace nexus::scripting
