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
    ChatOutputSink chatSink,
    RemoteEventSink remoteEventSink,
    int maxInstructionsPerCall)
    : resourceName_(std::move(resourceName)),
      isServerSide_(isServerSide),
      world_(world),
      permissions_(permissions),
      eventBus_(eventBus),
      chatSink_(std::move(chatSink)),
      remoteEventSink_(std::move(remoteEventSink)),
      maxInstructionsPerCall_(maxInstructionsPerCall) {
    L_ = luaL_newstate();
    lua_pushlightuserdata(L_, this);
    lua_setfield(L_, LUA_REGISTRYINDEX, kSelfRegistryKey);

    openSandboxedLibs();
    registerNexusBindings();
    registerMtaCompatGlobals();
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

    lua_pushcfunction(L_, &ScriptRuntime::luaSetPosition);
    lua_setfield(L_, -2, "setPosition");

    lua_pushcfunction(L_, &ScriptRuntime::luaGetOwner);
    lua_setfield(L_, -2, "getOwner");

    lua_pushcfunction(L_, &ScriptRuntime::luaSetOwner);
    lua_setfield(L_, -2, "setOwner");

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

void ScriptRuntime::registerMtaCompatGlobals() {
    // MTA-Blue style global root element & functions
    lua_pushinteger(L_, static_cast<lua_Integer>(world_.rootId()));
    lua_setglobal(L_, "root");
    lua_pushinteger(L_, static_cast<lua_Integer>(world_.rootId()));
    lua_setglobal(L_, "resourceRoot");

    auto reg = [&](const char* name, lua_CFunction fn) {
        lua_pushcfunction(L_, fn);
        lua_setglobal(L_, name);
    };

    reg("addEvent", &ScriptRuntime::luaAddEvent);
    reg("addEventHandler", &ScriptRuntime::luaAddEventHandler);
    reg("addCommandHandler", &ScriptRuntime::luaAddCommandHandler);
    reg("triggerEvent", &ScriptRuntime::luaEmitEvent);
    reg("triggerServerEvent", &ScriptRuntime::luaTriggerServerEvent);
    reg("triggerClientEvent", &ScriptRuntime::luaTriggerClientEvent);
    reg("outputChatBox", &ScriptRuntime::luaOutputChatBox);
    reg("outputDebugString", &ScriptRuntime::luaLog);

    reg("createVehicle", &ScriptRuntime::luaCreateVehicle);
    reg("createObject", &ScriptRuntime::luaCreateObject);
    reg("createMarker", &ScriptRuntime::luaCreateMarker);
    reg("destroyElement", &ScriptRuntime::luaDestroyElement);
    reg("getElementType", &ScriptRuntime::luaGetElementType);
    reg("getElementPosition", &ScriptRuntime::luaGetPosition);
    reg("setElementPosition", &ScriptRuntime::luaSetPosition);
    reg("setElementOwner", &ScriptRuntime::luaSetOwner);
    reg("getElementOwner", &ScriptRuntime::luaGetOwner);
    reg("getElementData", &ScriptRuntime::luaGetState);
    reg("setElementData", &ScriptRuntime::luaSetState);
    reg("getPlayerName", &ScriptRuntime::luaGetPlayerName);
    reg("getElementsByType", &ScriptRuntime::luaGetElementsByType);
    reg("hasObjectPermissionTo", &ScriptRuntime::luaHasPermission);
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
    if (luaL_loadfilex(L_, scriptPath.c_str(), "t") != LUA_OK) {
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
    if (val.empty() && elem->states.find(key) == elem->states.end()) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushlstring(L, val.data(), val.size());
    return 1;
}

int ScriptRuntime::luaSetState(lua_State* L) {
    auto* self = getSelf(L);
    if (!self->isServerSide_) {
        return luaL_error(L, "setState/setElementData is restricted to authoritative server scripts");
    }
    const auto id = static_cast<core::EntityId>(luaL_checkinteger(L, 1));
    const char* key = luaL_checkstring(L, 2);
    const char* val = lua_isnil(L, 3) ? "" : luaL_tolstring(L, 3, nullptr);
    const bool ok = self->world_.setState(id, key, val ? val : "");
    if (!lua_isnil(L, 3)) lua_pop(L, 1);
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

int ScriptRuntime::luaSetPosition(lua_State* L) {
    auto* self = getSelf(L);
    if (!self->isServerSide_) {
        return luaL_error(L, "setElementPosition is restricted to server scripts");
    }
    const auto id = static_cast<core::EntityId>(luaL_checkinteger(L, 1));
    const float x = static_cast<float>(luaL_checknumber(L, 2));
    const float y = static_cast<float>(luaL_checknumber(L, 3));
    const float z = static_cast<float>(luaL_optnumber(L, 4, 0.0));
    const bool ok = self->world_.setPosition(id, {x, y, z});
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int ScriptRuntime::luaGetOwner(lua_State* L) {
    auto* self = getSelf(L);
    const auto id = static_cast<core::EntityId>(luaL_checkinteger(L, 1));
    const auto* elem = self->world_.find(id);
    lua_pushinteger(L, elem ? static_cast<lua_Integer>(elem->ownerId) : 0);
    return 1;
}

int ScriptRuntime::luaSetOwner(lua_State* L) {
    auto* self = getSelf(L);
    if (!self->isServerSide_) {
        return luaL_error(L, "setElementOwner is restricted to server scripts");
    }
    const auto id = static_cast<core::EntityId>(luaL_checkinteger(L, 1));
    const auto ownerId = static_cast<core::EntityId>(luaL_checkinteger(L, 2));
    lua_pushboolean(L, self->world_.setOwner(id, ownerId) ? 1 : 0);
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

// --- MTA-Blue Style Global API Implementations ---

int ScriptRuntime::luaAddEvent(lua_State* L) {
    auto* self = getSelf(L);
    const std::string eventName = luaL_checkstring(L, 1);
    const bool allowRemote = (lua_gettop(L) >= 2) ? (lua_toboolean(L, 2) != 0) : false;
    self->eventBus_.registerEvent(eventName, allowRemote);
    lua_pushboolean(L, 1);
    return 1;
}

int ScriptRuntime::luaAddEventHandler(lua_State* L) {
    // MTA signature: addEventHandler(eventName, attachedToElement, handlerFunction)
    auto* self = getSelf(L);
    const std::string eventName = luaL_checkstring(L, 1);
    const auto attachedTo = static_cast<core::EntityId>(luaL_optinteger(L, 2, static_cast<lua_Integer>(self->world_.rootId())));
    luaL_checktype(L, 3, LUA_TFUNCTION);

    lua_pushvalue(L, 3);
    const int fnRef = luaL_ref(L, LUA_REGISTRYINDEX);
    self->luaCallbackRefs_.push_back(fnRef);

    const core::EntityId rootId = self->world_.rootId();
    self->eventBus_.subscribe(
        eventName,
        [self, fnRef, attachedTo, rootId](core::EventPayload& ev) {
            if (!self->L_) return;
            if (attachedTo != rootId && ev.sourceEntity != attachedTo && ev.targetEntity != attachedTo) {
                return;
            }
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
                const std::string err = lua_tostring(self->L_, -1) ? lua_tostring(self->L_, -1) : "handler error";
                core::Logger::error("Lua:" + self->resourceName_, "MTA handler error: " + err);
                lua_pop(self->L_, 1);
                return;
            }
            if (lua_isboolean(self->L_, -1) && !lua_toboolean(self->L_, -1)) {
                ev.cancelled = true;
            }
            lua_pop(self->L_, 1);
        },
        "res:" + self->resourceName_);

    lua_pushboolean(L, 1);
    return 1;
}

int ScriptRuntime::luaAddCommandHandler(lua_State* L) {
    // MTA signature: addCommandHandler(commandName, handlerFunction)
    auto* self = getSelf(L);
    const std::string cmdName = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);

    lua_pushvalue(L, 2);
    const int fnRef = luaL_ref(L, LUA_REGISTRYINDEX);
    self->luaCallbackRefs_.push_back(fnRef);

    self->eventBus_.subscribe(
        "cmd:" + cmdName,
        [self, fnRef, cmdName](core::EventPayload& ev) {
            if (!self->L_) return;
            lua_rawgeti(self->L_, LUA_REGISTRYINDEX, fnRef);
            if (!lua_isfunction(self->L_, -1)) {
                lua_pop(self->L_, 1);
                return;
            }
            lua_pushinteger(self->L_, static_cast<lua_Integer>(ev.sourceEntity));
            lua_pushlstring(self->L_, cmdName.data(), cmdName.size());
            const std::string argStr = ev.getArg("args", "");
            lua_pushlstring(self->L_, argStr.data(), argStr.size());
            self->armInstructionQuota();
            if (lua_pcall(self->L_, 3, 0, 0) != LUA_OK) {
                const std::string err = lua_tostring(self->L_, -1) ? lua_tostring(self->L_, -1) : "command error";
                core::Logger::error("Lua:" + self->resourceName_, "Command /" + cmdName + " error: " + err);
                lua_pop(self->L_, 1);
            }
        },
        "res:" + self->resourceName_);

    lua_pushboolean(L, 1);
    return 1;
}

int ScriptRuntime::luaTriggerServerEvent(lua_State* L) {
    auto* self = getSelf(L);
    const std::string eventName = luaL_checkstring(L, 1);
    const auto srcId = static_cast<core::EntityId>(luaL_optinteger(L, 2, 0));
    const std::string arg = luaL_optstring(L, 3, "");
    if (self->remoteEventSink_) {
        self->remoteEventSink_(eventName, srcId, self->world_.rootId(), arg);
        lua_pushboolean(L, 1);
        return 1;
    }
    lua_pushboolean(L, 0);
    return 1;
}

int ScriptRuntime::luaTriggerClientEvent(lua_State* L) {
    auto* self = getSelf(L);
    if (!self->isServerSide_) {
        return luaL_error(L, "triggerClientEvent is restricted to server scripts");
    }
    const std::string eventName = luaL_checkstring(L, 1);
    const auto targetOrRoot = static_cast<core::EntityId>(
        luaL_optinteger(L, 2, static_cast<lua_Integer>(self->world_.rootId())));
    const std::string arg = luaL_optstring(L, 3, "");
    if (self->remoteEventSink_) {
        self->remoteEventSink_(eventName, self->world_.rootId(), targetOrRoot, arg);
        lua_pushboolean(L, 1);
        return 1;
    }
    lua_pushboolean(L, 0);
    return 1;
}

int ScriptRuntime::luaOutputChatBox(lua_State* L) {
    auto* self = getSelf(L);
    const std::string text = luaL_checkstring(L, 1);
    const auto targetOrRoot = static_cast<core::EntityId>(
        luaL_optinteger(L, 2, static_cast<lua_Integer>(self->world_.rootId())));
    const auto r = static_cast<std::uint8_t>(luaL_optinteger(L, 3, 240));
    const auto g = static_cast<std::uint8_t>(luaL_optinteger(L, 4, 244));
    const auto b = static_cast<std::uint8_t>(luaL_optinteger(L, 5, 248));
    if (self->chatSink_) {
        self->chatSink_(targetOrRoot, text, r, g, b);
    } else {
        core::Logger::info("Chat", text);
    }
    lua_pushboolean(L, 1);
    return 1;
}

int ScriptRuntime::luaCreateVehicle(lua_State* L) {
    auto* self = getSelf(L);
    if (!self->isServerSide_) {
        return luaL_error(L, "createVehicle is restricted to authoritative server scripts");
    }
    const std::string modelTag = luaL_checkstring(L, 1);
    const float x = static_cast<float>(luaL_checknumber(L, 2));
    const float y = static_cast<float>(luaL_checknumber(L, 3));
    const float z = static_cast<float>(luaL_optnumber(L, 4, 0.0));
    const std::string label = luaL_optstring(L, 5, modelTag.c_str());

    const auto id = self->world_.createElement(core::EntityType::Vehicle, modelTag, label, {x, y, z});
    self->world_.setState(id, "locked", "false");
    self->world_.setState(id, "engine", "off");
    lua_pushinteger(L, static_cast<lua_Integer>(id));
    return 1;
}

int ScriptRuntime::luaCreateObject(lua_State* L) {
    auto* self = getSelf(L);
    if (!self->isServerSide_) {
        return luaL_error(L, "createObject is restricted to authoritative server scripts");
    }
    const std::string modelTag = luaL_checkstring(L, 1);
    const float x = static_cast<float>(luaL_checknumber(L, 2));
    const float y = static_cast<float>(luaL_checknumber(L, 3));
    const float z = static_cast<float>(luaL_optnumber(L, 4, 0.0));
    const std::string label = luaL_optstring(L, 5, modelTag.c_str());

    const auto id = self->world_.createElement(core::EntityType::Object, modelTag, label, {x, y, z});
    lua_pushinteger(L, static_cast<lua_Integer>(id));
    return 1;
}

int ScriptRuntime::luaCreateMarker(lua_State* L) {
    auto* self = getSelf(L);
    if (!self->isServerSide_) {
        return luaL_error(L, "createMarker is restricted to authoritative server scripts");
    }
    const float x = static_cast<float>(luaL_checknumber(L, 1));
    const float y = static_cast<float>(luaL_checknumber(L, 2));
    const float z = static_cast<float>(luaL_optnumber(L, 3, 0.0));
    const std::string markerType = luaL_optstring(L, 4, "cylinder");
    const float size = static_cast<float>(luaL_optnumber(L, 5, 1.5));
    const int r = static_cast<int>(luaL_optinteger(L, 6, 0));
    const int g = static_cast<int>(luaL_optinteger(L, 7, 229));
    const int b = static_cast<int>(luaL_optinteger(L, 8, 255));

    const auto id = self->world_.createElement(core::EntityType::Marker, markerType, "Marker", {x, y, z});
    self->world_.setState(id, "size", std::to_string(size));
    self->world_.setState(id, "color_r", std::to_string(r));
    self->world_.setState(id, "color_g", std::to_string(g));
    self->world_.setState(id, "color_b", std::to_string(b));
    lua_pushinteger(L, static_cast<lua_Integer>(id));
    return 1;
}

int ScriptRuntime::luaDestroyElement(lua_State* L) {
    auto* self = getSelf(L);
    if (!self->isServerSide_) {
        return luaL_error(L, "destroyElement is restricted to server scripts");
    }
    const auto id = static_cast<core::EntityId>(luaL_checkinteger(L, 1));
    lua_pushboolean(L, self->world_.destroyElement(id) ? 1 : 0);
    return 1;
}

int ScriptRuntime::luaGetElementType(lua_State* L) {
    auto* self = getSelf(L);
    const auto id = static_cast<core::EntityId>(luaL_checkinteger(L, 1));
    const auto* elem = self->world_.find(id);
    if (!elem) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushstring(L, core::entityTypeToString(elem->type));
    return 1;
}

int ScriptRuntime::luaGetPlayerName(lua_State* L) {
    auto* self = getSelf(L);
    const auto id = static_cast<core::EntityId>(luaL_checkinteger(L, 1));
    const auto* elem = self->world_.find(id);
    if (!elem) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushlstring(L, elem->displayName.data(), elem->displayName.size());
    return 1;
}

int ScriptRuntime::luaGetElementsByType(lua_State* L) {
    auto* self = getSelf(L);
    const std::string typeStr = luaL_checkstring(L, 1);
    const core::EntityType wanted = core::entityTypeFromString(typeStr);
    lua_newtable(L);
    int idx = 1;
    for (const auto& e : self->world_.snapshotAll()) {
        if (e.type == wanted) {
            lua_pushinteger(L, static_cast<lua_Integer>(e.id));
            lua_rawseti(L, -2, idx++);
        }
    }
    return 1;
}

} // namespace nexus::scripting
