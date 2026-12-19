/*****************************************************************************
 *  mta_port/client_logic — Gestionnaire de Ressources Client MTA:SA
 *  - Parse meta.xml via le véritable module upstream/mtasa-blue/Shared/XML (CXML).
 *  - Suit les ressources démarrées par le serveur via PACKET_ID_RESOURCE_START.
 *  Licence : GNU GPLv3
 *****************************************************************************/
#pragma once

#include "mta_port/client_element.hpp"
#include "mta_port/client_lua_manager.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace mta_port::client_logic {

struct ClientResourceRecord {
    std::string name;
    unsigned short netId{0};
    unsigned int startCounter{0};
    ElementID rootElementId{INVALID_ELEMENT_ID};
    ElementID dynamicElementRootId{INVALID_ELEMENT_ID};
    std::string minServerVersion;
    std::string minClientVersion;
    bool oopEnabled{false};
    int downloadPriorityGroup{0};
    bool runningLocally{false};
    std::vector<std::string> clientScripts;
};

class MtaClientResourceManager {
public:
    MtaClientResourceManager(
        MtaClientElementManager& elements,
        MtaClientLuaManager& luaManager);
    ~MtaClientResourceManager() = default;

    void reset();

    // Enregistre une ressource annoncée par le serveur (PACKET_ID_RESOURCE_START)
    ClientResourceRecord& registerRemoteResource(const ClientResourceRecord& rec);
    bool stopResource(const std::string& name);
    bool stopResourceByNetId(unsigned short netId);

    // Charge localement une ressource MTA (meta.xml via upstream/mtasa-blue Shared/XML)
    bool loadLocalResourceFromDir(
        const std::string& resourceName,
        const std::string& resourceDir,
        std::string& outError);

    const std::vector<ClientResourceRecord>& resources() const noexcept { return m_resources; }
    const ClientResourceRecord* findByName(const std::string& name) const;

private:
    MtaClientElementManager& m_elements;
    MtaClientLuaManager& m_luaManager;
    std::vector<ClientResourceRecord> m_resources;
};

}  // namespace mta_port::client_logic
