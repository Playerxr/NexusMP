/*****************************************************************************
 *  mta_port/client_logic — Implémentation MtaClientResourceManager
 *  Utilise le véritable CXML de upstream/mtasa-blue/Shared/XML/.
 *  Licence : GNU GPLv3
 *****************************************************************************/
#include "mta_port/client_resource_manager.hpp"
#include "mta_port/android_game_backend.hpp"

#include <xml/CXML.h>
#include <xml/CXMLFile.h>
#include <xml/CXMLNode.h>

#include <algorithm>
#include <filesystem>

namespace mta_port::client_logic {

MtaClientResourceManager::MtaClientResourceManager(
    MtaClientElementManager& elements,
    MtaClientLuaManager& luaManager)
    : m_elements(elements), m_luaManager(luaManager) {}

void MtaClientResourceManager::reset() {
    m_resources.clear();
}

ClientResourceRecord& MtaClientResourceManager::registerRemoteResource(const ClientResourceRecord& rec) {
    for (auto& existing : m_resources) {
        if (existing.name == rec.name) {
            existing = rec;
            return existing;
        }
    }
    m_resources.push_back(rec);
    auto& stored = m_resources.back();
    if (stored.rootElementId != INVALID_ELEMENT_ID) {
        m_elements.createElement(
            stored.rootElementId,
            eClientEntityType::RESOURCE,
            stored.name,
            m_elements.rootElement());
    }
    return stored;
}

bool MtaClientResourceManager::stopResource(const std::string& name) {
    m_luaManager.stopResourceVm(name);
    const auto it = std::find_if(
        m_resources.begin(), m_resources.end(),
        [&](const ClientResourceRecord& r) { return r.name == name; });
    if (it == m_resources.end()) return false;
    if (it->rootElementId != INVALID_ELEMENT_ID) {
        m_elements.destroyElement(it->rootElementId);
    }
    m_resources.erase(it);
    return true;
}

bool MtaClientResourceManager::stopResourceByNetId(unsigned short netId) {
    for (const auto& r : m_resources) {
        if (r.netId == netId) {
            const std::string name = r.name;
            return stopResource(name);
        }
    }
    return false;
}

bool MtaClientResourceManager::loadLocalResourceFromDir(
    const std::string& resourceName,
    const std::string& resourceDir,
    std::string& outError) {
    namespace fs = std::filesystem;
    const fs::path metaPath = fs::path(resourceDir) / "meta.xml";

    CXML* xml = mta_port::game_android::GetProcessXmlInterface();
    if (!xml) {
        outError = "CXML (upstream/mtasa-blue/Shared/XML) indisponible";
        return false;
    }

    CXMLFile* file = xml->CreateXML(metaPath.string().c_str(), false, true);
    if (!file || !file->Parse()) {
        if (file) xml->DeleteXML(file);
        outError = "Impossible de parser meta.xml : " + metaPath.string();
        return false;
    }

    CXMLNode* root = file->GetRootNode();
    if (!root || root->GetTagName() != "meta") {
        xml->DeleteXML(file);
        outError = "Noeud racine <meta> absent dans " + metaPath.string();
        return false;
    }

    ClientResourceRecord rec{};
    rec.name = resourceName;
    rec.runningLocally = true;

    CClientEntity* resRoot = m_elements.createClientElement(
        eClientEntityType::RESOURCE, resourceName, m_elements.rootElement());
    rec.rootElementId = resRoot ? resRoot->GetID() : INVALID_ELEMENT_ID;

    MtaClientLuaVm* vm = m_luaManager.createResourceVm(resourceName, resRoot);
    if (!vm) {
        xml->DeleteXML(file);
        outError = "Echec de creation de la VM Lua 5.1 pour " + resourceName;
        return false;
    }

    const unsigned int count = root->GetSubNodeCount();
    for (unsigned int i = 0; i < count; ++i) {
        CXMLNode* child = root->GetSubNode(i);
        if (!child || child->GetTagName() != "script") continue;
        const std::string typeAttr = child->GetAttributeValue("type");
        const std::string srcAttr = child->GetAttributeValue("src");
        if (srcAttr.empty()) continue;
        if (typeAttr == "client" || typeAttr == "shared") {
            rec.clientScripts.push_back(srcAttr);
            const fs::path scriptPath = fs::path(resourceDir) / srcAttr;
            std::string scriptErr;
            if (!vm->loadScriptFile(scriptPath.string(), scriptErr)) {
                xml->DeleteXML(file);
                m_luaManager.stopResourceVm(resourceName);
                outError = scriptErr;
                return false;
            }
        }
    }

    xml->DeleteXML(file);
    registerRemoteResource(rec);
    m_luaManager.triggerEvent("onClientResourceStart", resRoot, {resourceName});
    return true;
}

const ClientResourceRecord* MtaClientResourceManager::findByName(const std::string& name) const {
    for (const auto& r : m_resources) {
        if (r.name == name) return &r;
    }
    return nullptr;
}

}  // namespace mta_port::client_logic
