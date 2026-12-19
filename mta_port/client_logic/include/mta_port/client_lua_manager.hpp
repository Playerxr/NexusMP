/*****************************************************************************
 *  mta_port/client_logic — Moteur Lua 5.1.5 Client MTA:SA
 *  Utilise directement :
 *    - upstream/mtasa-blue/vendor/lua (Lua 5.1.5 VM officielle MTA)
 *    - upstream/mtasa-blue/Client/mods/deathmatch/logic/CEvents.cpp
 *    - upstream/mtasa-blue/Client/mods/deathmatch/logic/CElementArray.cpp
 *    - upstream/mtasa-blue/Shared/mods/deathmatch/logic/CZoneNames.cpp
 *  Licence : GNU GPLv3
 *****************************************************************************/
#pragma once

#ifndef SHARED_UTIL_WITH_FAST_HASH_MAP
    #define SHARED_UTIL_WITH_FAST_HASH_MAP 1
#endif

#include <SharedUtil.h>
#include <CEvents.h>
#include <CZoneNames.h>

#include "mta_port/client_element.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct lua_State;

namespace mta_port::client_logic {

struct ClientChatLine {
    std::string text;
    unsigned char r{235};
    unsigned char g{221};
    unsigned char b{178};
    bool colorCoded{false};
};

using ChatCallback = std::function<void(const ClientChatLine&)>;
using ServerEventCallback = std::function<void(const std::string& eventName, ElementID sourceId, const std::vector<std::string>& args)>;

struct LuaEventHandlerEntry {
    std::string eventName;
    ElementID attachedElementId{INVALID_ELEMENT_ID};
    int luaFuncRef{-1};
    bool propagated{true};
    std::string resourceName;
};

struct LuaCommandEntry {
    std::string commandName;
    int luaFuncRef{-1};
    std::string resourceName;
};

class MtaClientLuaVm {
public:
    MtaClientLuaVm(
        std::string resourceName,
        CClientEntity* resourceRoot,
        MtaClientElementManager& elements,
        CEvents& events,
        CZoneNames& zones,
        ChatCallback chatCb,
        ServerEventCallback serverEventCb);
    ~MtaClientLuaVm();

    MtaClientLuaVm(const MtaClientLuaVm&) = delete;
    MtaClientLuaVm& operator=(const MtaClientLuaVm&) = delete;

    bool loadScriptString(const std::string& code, const std::string& chunkName, std::string& outError);
    bool loadScriptFile(const std::string& filePath, std::string& outError);

    bool dispatchEvent(
        const std::string& eventName,
        CClientEntity* sourceElement,
        const std::vector<std::string>& args);

    bool executeCommand(const std::string& commandName, const std::vector<std::string>& args);

    const std::string& resourceName() const noexcept { return m_resourceName; }
    CClientEntity* resourceRoot() const noexcept { return m_resourceRoot; }
    lua_State* state() const noexcept { return m_L; }

    // Internal callbacks invoked by Lua C bindings
    void registerEventHandler(const std::string& name, ElementID attachedId, int funcRef, bool propagated);
    void registerCommandHandler(const std::string& cmd, int funcRef);
    void emitChat(const ClientChatLine& line);
    void emitServerEvent(const std::string& eventName, ElementID sourceId, const std::vector<std::string>& args);

    MtaClientElementManager& elements() noexcept { return m_elements; }
    CEvents& events() noexcept { return m_events; }
    CZoneNames& zones() noexcept { return m_zones; }

private:
    void registerMtaClientBindings();
    void pushElementHandle(CClientEntity* elem);
    CClientEntity* readElementHandle(int stackIndex) const;

    std::string m_resourceName;
    CClientEntity* m_resourceRoot{nullptr};
    MtaClientElementManager& m_elements;
    CEvents& m_events;
    CZoneNames& m_zones;
    ChatCallback m_chatCb;
    ServerEventCallback m_serverEventCb;
    lua_State* m_L{nullptr};
    std::vector<LuaEventHandlerEntry> m_handlers;
    std::vector<LuaCommandEntry> m_commands;
};

class MtaClientLuaManager {
public:
    MtaClientLuaManager(
        MtaClientElementManager& elements,
        CZoneNames& zones,
        ChatCallback chatCb,
        ServerEventCallback serverEventCb);
    ~MtaClientLuaManager();

    void reset();

    MtaClientLuaVm* createResourceVm(const std::string& resourceName, CClientEntity* resourceRoot);
    bool stopResourceVm(const std::string& resourceName);
    MtaClientLuaVm* findResourceVm(const std::string& resourceName) const;

    // Déclenche un événement MTA sur toutes les VMs actives avec pile PreEventPulse/PostEventPulse de CEvents
    bool triggerEvent(
        const std::string& eventName,
        CClientEntity* sourceElement,
        const std::vector<std::string>& args = {});

    bool executeCommand(const std::string& commandLine);

    CEvents& events() noexcept { return m_events; }
    std::size_t vmCount() const noexcept { return m_vms.size(); }

private:
    void registerBuiltinEvents();

    MtaClientElementManager& m_elements;
    CZoneNames& m_zones;
    CEvents m_events;
    ChatCallback m_chatCb;
    ServerEventCallback m_serverEventCb;
    std::vector<std::unique_ptr<MtaClientLuaVm>> m_vms;
};

}  // namespace mta_port::client_logic
