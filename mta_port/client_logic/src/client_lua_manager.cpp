/*****************************************************************************
 *  mta_port/client_logic — Implémentation du moteur Lua 5.1.5 Client MTA:SA
 *  Licence : GNU GPLv3
 *****************************************************************************/
#include "mta_port/client_lua_manager.hpp"

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

#include <algorithm>
#include <fstream>
#include <sstream>

namespace mta_port::client_logic {

namespace {

constexpr const char* kVmRegistryKey = "mta_port_client_vm";
constexpr const char* kElemMetatable = "mta_port_element_mt";

MtaClientLuaVm* getVm(lua_State* L) {
    lua_pushstring(L, kVmRegistryKey);
    lua_rawget(L, LUA_REGISTRYINDEX);
    auto* vm = static_cast<MtaClientLuaVm*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return vm;
}

void pushElementUserdata(lua_State* L, CClientEntity* elem) {
    if (!elem) {
        lua_pushnil(L);
        return;
    }
    auto* idSlot = static_cast<unsigned int*>(lua_newuserdata(L, sizeof(unsigned int)));
    *idSlot = elem->GetID().Value();
    luaL_getmetatable(L, kElemMetatable);
    lua_setmetatable(L, -2);
}

CClientEntity* toElementUserdata(lua_State* L, int idx) {
    if (lua_isnil(L, idx) || lua_isnone(L, idx)) {
        return nullptr;
    }
    if (lua_isuserdata(L, idx)) {
        auto* idSlot = static_cast<unsigned int*>(luaL_checkudata(L, idx, kElemMetatable));
        if (idSlot) {
            return CElementIDs::GetElement(ElementID(*idSlot));
        }
    }
    return nullptr;
}

int luaElemEq(lua_State* L) {
    auto* a = static_cast<unsigned int*>(luaL_checkudata(L, 1, kElemMetatable));
    auto* b = static_cast<unsigned int*>(luaL_checkudata(L, 2, kElemMetatable));
    lua_pushboolean(L, (a && b && *a == *b) ? 1 : 0);
    return 1;
}

int luaOutputChatBox(lua_State* L) {
    auto* vm = getVm(L);
    if (!vm) return 0;
    const char* text = luaL_checkstring(L, 1);
    ClientChatLine line{};
    line.text = text ? text : "";
    if (lua_isnumber(L, 2)) line.r = static_cast<unsigned char>(std::clamp(static_cast<int>(lua_tonumber(L, 2)), 0, 255));
    if (lua_isnumber(L, 3)) line.g = static_cast<unsigned char>(std::clamp(static_cast<int>(lua_tonumber(L, 3)), 0, 255));
    if (lua_isnumber(L, 4)) line.b = static_cast<unsigned char>(std::clamp(static_cast<int>(lua_tonumber(L, 4)), 0, 255));
    if (lua_isboolean(L, 5)) line.colorCoded = lua_toboolean(L, 5) != 0;
    vm->emitChat(line);
    lua_pushboolean(L, 1);
    return 1;
}

int luaAddEvent(lua_State* L) {
    auto* vm = getVm(L);
    if (!vm) return 0;
    const char* name = luaL_checkstring(L, 1);
    const bool allowRemote = lua_isboolean(L, 2) ? (lua_toboolean(L, 2) != 0) : false;
    const bool ok = vm->events().AddEvent(name, "", nullptr, allowRemote);
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int luaAddEventHandler(lua_State* L) {
    auto* vm = getVm(L);
    if (!vm) return 0;
    const char* eventName = luaL_checkstring(L, 1);
    CClientEntity* attached = toElementUserdata(L, 2);
    luaL_checktype(L, 3, LUA_TFUNCTION);
    const bool propagated = lua_isboolean(L, 4) ? (lua_toboolean(L, 4) != 0) : true;
    if (!attached) {
        lua_pushboolean(L, 0);
        return 1;
    }
    lua_pushvalue(L, 3);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    vm->registerEventHandler(eventName, attached->GetID(), ref, propagated);
    lua_pushboolean(L, 1);
    return 1;
}

int luaTriggerEvent(lua_State* L) {
    auto* vm = getVm(L);
    if (!vm) return 0;
    const char* eventName = luaL_checkstring(L, 1);
    CClientEntity* source = toElementUserdata(L, 2);
    std::vector<std::string> args;
    const int top = lua_gettop(L);
    for (int i = 3; i <= top; ++i) {
        if (lua_isstring(L, i)) {
            args.emplace_back(lua_tostring(L, i));
        } else if (lua_isnumber(L, i)) {
            args.emplace_back(std::to_string(lua_tonumber(L, i)));
        } else if (lua_isboolean(L, i)) {
            args.emplace_back(lua_toboolean(L, i) ? "true" : "false");
        }
    }
    vm->events().PreEventPulse();
    vm->dispatchEvent(eventName, source ? source : vm->elements().rootElement(), args);
    vm->events().PostEventPulse();
    lua_pushboolean(L, vm->events().WasEventCancelled() ? 0 : 1);
    return 1;
}

int luaTriggerServerEvent(lua_State* L) {
    auto* vm = getVm(L);
    if (!vm) return 0;
    const char* eventName = luaL_checkstring(L, 1);
    CClientEntity* source = toElementUserdata(L, 2);
    std::vector<std::string> args;
    const int top = lua_gettop(L);
    for (int i = 3; i <= top; ++i) {
        if (lua_isstring(L, i)) args.emplace_back(lua_tostring(L, i));
    }
    vm->emitServerEvent(eventName, source ? source->GetID() : INVALID_ELEMENT_ID, args);
    lua_pushboolean(L, 1);
    return 1;
}

int luaAddCommandHandler(lua_State* L) {
    auto* vm = getVm(L);
    if (!vm) return 0;
    const char* cmd = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_pushvalue(L, 2);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    vm->registerCommandHandler(cmd, ref);
    lua_pushboolean(L, 1);
    return 1;
}

int luaCancelEvent(lua_State* L) {
    auto* vm = getVm(L);
    if (!vm) return 0;
    vm->events().CancelEvent(true);
    lua_pushboolean(L, 1);
    return 1;
}

int luaWasEventCancelled(lua_State* L) {
    auto* vm = getVm(L);
    if (!vm) return 0;
    lua_pushboolean(L, vm->events().WasEventCancelled() ? 1 : 0);
    return 1;
}

int luaGetRootElement(lua_State* L) {
    auto* vm = getVm(L);
    pushElementUserdata(L, vm ? vm->elements().rootElement() : nullptr);
    return 1;
}

int luaGetLocalPlayer(lua_State* L) {
    auto* vm = getVm(L);
    pushElementUserdata(L, vm ? vm->elements().localPlayer() : nullptr);
    return 1;
}

int luaGetResourceRootElement(lua_State* L) {
    auto* vm = getVm(L);
    pushElementUserdata(L, vm ? vm->resourceRoot() : nullptr);
    return 1;
}

int luaCreateElement(lua_State* L) {
    auto* vm = getVm(L);
    if (!vm) return 0;
    const char* typeStr = luaL_checkstring(L, 1);
    const char* nameStr = luaL_optstring(L, 2, "");
    eClientEntityType type = eClientEntityType::DUMMY;
    if (std::string(typeStr) == "vehicle") type = eClientEntityType::VEHICLE;
    else if (std::string(typeStr) == "ped") type = eClientEntityType::PED;
    else if (std::string(typeStr) == "object") type = eClientEntityType::OBJECT;
    else if (std::string(typeStr) == "marker") type = eClientEntityType::MARKER;
    else if (std::string(typeStr) == "blip") type = eClientEntityType::BLIP;
    CClientEntity* elem = vm->elements().createClientElement(type, nameStr, vm->resourceRoot());
    pushElementUserdata(L, elem);
    return 1;
}

int luaDestroyElement(lua_State* L) {
    auto* vm = getVm(L);
    CClientEntity* elem = toElementUserdata(L, 1);
    const bool ok = (vm && elem) ? vm->elements().destroyElement(elem->GetID()) : false;
    lua_pushboolean(L, ok ? 1 : 0);
    return 1;
}

int luaGetElementType(lua_State* L) {
    CClientEntity* elem = toElementUserdata(L, 1);
    if (!elem) {
        lua_pushboolean(L, 0);
        return 1;
    }
    lua_pushstring(L, elem->GetTypeName());
    return 1;
}

int luaGetElementPosition(lua_State* L) {
    CClientEntity* elem = toElementUserdata(L, 1);
    if (!elem) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const CVector& p = elem->GetPosition();
    lua_pushnumber(L, p.fX);
    lua_pushnumber(L, p.fY);
    lua_pushnumber(L, p.fZ);
    return 3;
}

int luaSetElementPosition(lua_State* L) {
    CClientEntity* elem = toElementUserdata(L, 1);
    if (!elem) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const float x = static_cast<float>(luaL_checknumber(L, 2));
    const float y = static_cast<float>(luaL_checknumber(L, 3));
    const float z = static_cast<float>(luaL_checknumber(L, 4));
    elem->SetPosition(CVector(x, y, z));
    lua_pushboolean(L, 1);
    return 1;
}

int luaGetElementData(lua_State* L) {
    CClientEntity* elem = toElementUserdata(L, 1);
    const char* key = luaL_checkstring(L, 2);
    std::string val;
    if (!elem || !elem->GetElementData(key, val)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    lua_pushstring(L, val.c_str());
    return 1;
}

int luaSetElementData(lua_State* L) {
    CClientEntity* elem = toElementUserdata(L, 1);
    const char* key = luaL_checkstring(L, 2);
    const char* val = luaL_checkstring(L, 3);
    if (!elem) {
        lua_pushboolean(L, 0);
        return 1;
    }
    elem->SetElementData(key, val);
    lua_pushboolean(L, 1);
    return 1;
}

int luaGetPlayerName(lua_State* L) {
    CClientEntity* elem = toElementUserdata(L, 1);
    if (!elem) {
        lua_pushboolean(L, 0);
        return 1;
    }
    lua_pushstring(L, elem->GetName().c_str());
    return 1;
}

int luaGetZoneName(lua_State* L) {
    auto* vm = getVm(L);
    if (!vm) return 0;
    const float x = static_cast<float>(luaL_checknumber(L, 1));
    const float y = static_cast<float>(luaL_checknumber(L, 2));
    const float z = static_cast<float>(luaL_checknumber(L, 3));
    const bool citiesOnly = lua_isboolean(L, 4) ? (lua_toboolean(L, 4) != 0) : false;
    const CVector pos(x, y, z);
    const char* name = citiesOnly ? vm->zones().GetCityName(pos) : vm->zones().GetZoneName(pos);
    lua_pushstring(L, name ? name : "Unknown");
    return 1;
}

}  // namespace

MtaClientLuaVm::MtaClientLuaVm(
    std::string resourceName,
    CClientEntity* resourceRoot,
    MtaClientElementManager& elements,
    CEvents& events,
    CZoneNames& zones,
    ChatCallback chatCb,
    ServerEventCallback serverEventCb)
    : m_resourceName(std::move(resourceName)),
      m_resourceRoot(resourceRoot),
      m_elements(elements),
      m_events(events),
      m_zones(zones),
      m_chatCb(std::move(chatCb)),
      m_serverEventCb(std::move(serverEventCb)) {
    // Véritable VM Lua 5.1.5 de upstream/mtasa-blue/vendor/lua
    m_L = luaL_newstate(this);
    if (m_L) {
        // Ouvre uniquement les bibliothèques sûres (sandbox : pas d'io/os.execute/debug)
        lua_pushcfunction(m_L, luaopen_base); lua_call(m_L, 0, 0);
        lua_pushcfunction(m_L, luaopen_table); lua_call(m_L, 0, 0);
        lua_pushcfunction(m_L, luaopen_string); lua_call(m_L, 0, 0);
        lua_pushcfunction(m_L, luaopen_math); lua_call(m_L, 0, 0);

        // Supprime dofile/loadfile du sandbox client
        lua_pushnil(m_L); lua_setglobal(m_L, "dofile");
        lua_pushnil(m_L); lua_setglobal(m_L, "loadfile");

        lua_pushstring(m_L, kVmRegistryKey);
        lua_pushlightuserdata(m_L, this);
        lua_rawset(m_L, LUA_REGISTRYINDEX);

        if (luaL_newmetatable(m_L, kElemMetatable)) {
            lua_pushstring(m_L, "__eq");
            lua_pushcfunction(m_L, luaElemEq);
            lua_settable(m_L, -3);
        }
        lua_pop(m_L, 1);

        registerMtaClientBindings();
    }
}

MtaClientLuaVm::~MtaClientLuaVm() {
    if (m_L) {
        for (const auto& h : m_handlers) {
            if (h.luaFuncRef >= 0) luaL_unref(m_L, LUA_REGISTRYINDEX, h.luaFuncRef);
        }
        for (const auto& c : m_commands) {
            if (c.luaFuncRef >= 0) luaL_unref(m_L, LUA_REGISTRYINDEX, c.luaFuncRef);
        }
        lua_close(m_L);
        m_L = nullptr;
    }
}

void MtaClientLuaVm::registerMtaClientBindings() {
    lua_register(m_L, "outputChatBox", luaOutputChatBox);
    lua_register(m_L, "addEvent", luaAddEvent);
    lua_register(m_L, "addEventHandler", luaAddEventHandler);
    lua_register(m_L, "triggerEvent", luaTriggerEvent);
    lua_register(m_L, "triggerServerEvent", luaTriggerServerEvent);
    lua_register(m_L, "addCommandHandler", luaAddCommandHandler);
    lua_register(m_L, "cancelEvent", luaCancelEvent);
    lua_register(m_L, "wasEventCancelled", luaWasEventCancelled);
    lua_register(m_L, "getRootElement", luaGetRootElement);
    lua_register(m_L, "getLocalPlayer", luaGetLocalPlayer);
    lua_register(m_L, "getResourceRootElement", luaGetResourceRootElement);
    lua_register(m_L, "createElement", luaCreateElement);
    lua_register(m_L, "destroyElement", luaDestroyElement);
    lua_register(m_L, "getElementType", luaGetElementType);
    lua_register(m_L, "getElementPosition", luaGetElementPosition);
    lua_register(m_L, "setElementPosition", luaSetElementPosition);
    lua_register(m_L, "getElementData", luaGetElementData);
    lua_register(m_L, "setElementData", luaSetElementData);
    lua_register(m_L, "getPlayerName", luaGetPlayerName);
    lua_register(m_L, "getZoneName", luaGetZoneName);

    // Variables globales standard MTA client
    pushElementHandle(m_elements.rootElement());
    lua_setglobal(m_L, "root");
    pushElementHandle(m_elements.localPlayer());
    lua_setglobal(m_L, "localPlayer");
    pushElementHandle(m_resourceRoot);
    lua_setglobal(m_L, "resourceRoot");
}

void MtaClientLuaVm::pushElementHandle(CClientEntity* elem) {
    pushElementUserdata(m_L, elem);
}

CClientEntity* MtaClientLuaVm::readElementHandle(int stackIndex) const {
    return toElementUserdata(m_L, stackIndex);
}

bool MtaClientLuaVm::loadScriptString(const std::string& code, const std::string& chunkName, std::string& outError) {
    if (!m_L) {
        outError = "Lua 5.1 VM non initialisée";
        return false;
    }
    // Met à jour localPlayer avant d'exécuter le script
    pushElementHandle(m_elements.localPlayer());
    lua_setglobal(m_L, "localPlayer");

    if (luaL_loadbuffer(m_L, code.data(), code.size(), chunkName.c_str()) != 0) {
        outError = lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "Erreur de syntaxe Lua";
        lua_pop(m_L, 1);
        return false;
    }
    if (lua_pcall(m_L, 0, 0, 0) != 0) {
        outError = lua_tostring(m_L, -1) ? lua_tostring(m_L, -1) : "Erreur d'exécution Lua";
        lua_pop(m_L, 1);
        return false;
    }
    return true;
}

bool MtaClientLuaVm::loadScriptFile(const std::string& filePath, std::string& outError) {
    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs) {
        outError = "Impossible d'ouvrir le script : " + filePath;
        return false;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return loadScriptString(ss.str(), "@" + filePath, outError);
}

void MtaClientLuaVm::registerEventHandler(const std::string& name, ElementID attachedId, int funcRef, bool propagated) {
    LuaEventHandlerEntry entry{};
    entry.eventName = name;
    entry.attachedElementId = attachedId;
    entry.luaFuncRef = funcRef;
    entry.propagated = propagated;
    entry.resourceName = m_resourceName;
    m_handlers.push_back(std::move(entry));
}

void MtaClientLuaVm::registerCommandHandler(const std::string& cmd, int funcRef) {
    LuaCommandEntry entry{};
    entry.commandName = cmd;
    entry.luaFuncRef = funcRef;
    entry.resourceName = m_resourceName;
    m_commands.push_back(std::move(entry));
}

void MtaClientLuaVm::emitChat(const ClientChatLine& line) {
    if (m_chatCb) m_chatCb(line);
}

void MtaClientLuaVm::emitServerEvent(const std::string& eventName, ElementID sourceId, const std::vector<std::string>& args) {
    if (m_serverEventCb) m_serverEventCb(eventName, sourceId, args);
}

bool MtaClientLuaVm::dispatchEvent(
    const std::string& eventName,
    CClientEntity* sourceElement,
    const std::vector<std::string>& args) {
    if (!m_L || !sourceElement) return false;
    bool invokedAny = false;

    pushElementHandle(m_elements.localPlayer());
    lua_setglobal(m_L, "localPlayer");

    for (const auto& h : m_handlers) {
        if (h.eventName != eventName) continue;
        CClientEntity* attached = CElementIDs::GetElement(h.attachedElementId);
        if (!attached) continue;
        const bool match = (attached == sourceElement) ||
                           (h.propagated && sourceElement->IsChildOf(attached));
        if (!match) continue;

        pushElementHandle(sourceElement);
        lua_setglobal(m_L, "source");
        lua_pushstring(m_L, eventName.c_str());
        lua_setglobal(m_L, "eventName");

        lua_rawgeti(m_L, LUA_REGISTRYINDEX, h.luaFuncRef);
        for (const auto& a : args) {
            lua_pushlstring(m_L, a.data(), a.size());
        }
        if (lua_pcall(m_L, static_cast<int>(args.size()), 0, 0) != 0) {
            lua_pop(m_L, 1);
        } else {
            invokedAny = true;
        }
    }
    return invokedAny;
}

bool MtaClientLuaVm::executeCommand(const std::string& commandName, const std::vector<std::string>& args) {
    if (!m_L) return false;
    bool handled = false;
    for (const auto& c : m_commands) {
        if (c.commandName != commandName) continue;
        lua_rawgeti(m_L, LUA_REGISTRYINDEX, c.luaFuncRef);
        lua_pushlstring(m_L, commandName.data(), commandName.size());
        for (const auto& a : args) {
            lua_pushlstring(m_L, a.data(), a.size());
        }
        if (lua_pcall(m_L, static_cast<int>(args.size()) + 1, 0, 0) != 0) {
            lua_pop(m_L, 1);
        } else {
            handled = true;
        }
    }
    return handled;
}

MtaClientLuaManager::MtaClientLuaManager(
    MtaClientElementManager& elements,
    CZoneNames& zones,
    ChatCallback chatCb,
    ServerEventCallback serverEventCb)
    : m_elements(elements),
      m_zones(zones),
      m_chatCb(std::move(chatCb)),
      m_serverEventCb(std::move(serverEventCb)) {
    registerBuiltinEvents();
}

MtaClientLuaManager::~MtaClientLuaManager() {
    m_vms.clear();
}

void MtaClientLuaManager::registerBuiltinEvents() {
    m_events.AddEvent("onClientResourceStart", "resource", nullptr, false);
    m_events.AddEvent("onClientResourceStop", "resource", nullptr, false);
    m_events.AddEvent("onClientPlayerJoin", "", nullptr, false);
    m_events.AddEvent("onClientPlayerQuit", "reason", nullptr, false);
    m_events.AddEvent("onClientChatMessage", "text, r, g, b", nullptr, false);
    m_events.AddEvent("onClientRender", "", nullptr, false);
}

void MtaClientLuaManager::reset() {
    m_vms.clear();
}

MtaClientLuaVm* MtaClientLuaManager::createResourceVm(const std::string& resourceName, CClientEntity* resourceRoot) {
    stopResourceVm(resourceName);
    auto vm = std::make_unique<MtaClientLuaVm>(
        resourceName, resourceRoot, m_elements, m_events, m_zones, m_chatCb, m_serverEventCb);
    MtaClientLuaVm* raw = vm.get();
    m_vms.push_back(std::move(vm));
    return raw;
}

bool MtaClientLuaManager::stopResourceVm(const std::string& resourceName) {
    const auto it = std::find_if(
        m_vms.begin(), m_vms.end(),
        [&](const std::unique_ptr<MtaClientLuaVm>& vm) { return vm->resourceName() == resourceName; });
    if (it == m_vms.end()) return false;
    m_vms.erase(it);
    return true;
}

MtaClientLuaVm* MtaClientLuaManager::findResourceVm(const std::string& resourceName) const {
    for (const auto& vm : m_vms) {
        if (vm->resourceName() == resourceName) return vm.get();
    }
    return nullptr;
}

bool MtaClientLuaManager::triggerEvent(
    const std::string& eventName,
    CClientEntity* sourceElement,
    const std::vector<std::string>& args) {
    CClientEntity* src = sourceElement ? sourceElement : m_elements.rootElement();
    if (!src) return false;
    m_events.PreEventPulse();
    for (const auto& vm : m_vms) {
        vm->dispatchEvent(eventName, src, args);
    }
    m_events.PostEventPulse();
    return !m_events.WasEventCancelled();
}

bool MtaClientLuaManager::executeCommand(const std::string& commandLine) {
    std::istringstream iss(commandLine);
    std::string cmd;
    if (!(iss >> cmd)) return false;
    if (!cmd.empty() && cmd[0] == '/') {
        cmd.erase(cmd.begin());
    }
    std::vector<std::string> args;
    std::string tok;
    while (iss >> tok) args.push_back(tok);
    bool handled = false;
    for (const auto& vm : m_vms) {
        if (vm->executeCommand(cmd, args)) handled = true;
    }
    return handled;
}

}  // namespace mta_port::client_logic
