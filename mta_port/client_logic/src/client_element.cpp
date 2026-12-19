/*****************************************************************************
 *  mta_port/client_logic — Implémentation de CClientEntity & MtaClientElementManager
 *  Connecté directement au tableau CElementIDs de upstream/mtasa-blue.
 *  Licence : GNU GPLv3
 *****************************************************************************/
#include "mta_port/client_element.hpp"

#include <algorithm>
#include <mutex>

namespace {

std::once_flag gElementArrayInitFlag;

void ensureElementIdsInitialized() {
    std::call_once(gElementArrayInitFlag, []() {
        CElementIDs::Initialize();
    });
}

}  // namespace

const char* ClientEntityTypeToString(eClientEntityType type) {
    switch (type) {
        case eClientEntityType::DUMMY: return "dummy";
        case eClientEntityType::PLAYER: return "player";
        case eClientEntityType::VEHICLE: return "vehicle";
        case eClientEntityType::OBJECT: return "object";
        case eClientEntityType::MARKER: return "marker";
        case eClientEntityType::BLIP: return "blip";
        case eClientEntityType::PICKUP: return "pickup";
        case eClientEntityType::RADAR_AREA: return "radararea";
        case eClientEntityType::TEAM: return "team";
        case eClientEntityType::PED: return "ped";
        case eClientEntityType::COLSHAPE: return "colshape";
        case eClientEntityType::WATER: return "water";
        case eClientEntityType::WEAPON: return "weapon";
        case eClientEntityType::ROOT: return "root";
        case eClientEntityType::BUILDING: return "building";
        case eClientEntityType::RESOURCE: return "resource";
        default: return "unknown";
    }
}

CClientEntity::CClientEntity(ElementID id, eClientEntityType type, std::string name)
    : m_type(type), m_name(std::move(name)) {
    ensureElementIdsInitialized();
    if (id == INVALID_ELEMENT_ID) {
        m_id = CElementIDs::PopClientID();
        m_ownsClientAllocatedId = (m_id != INVALID_ELEMENT_ID);
    } else {
        m_id = id;
        m_ownsClientAllocatedId = false;
    }
    registerInTable();
}

CClientEntity::~CClientEntity() {
    SetParent(nullptr);
    // Detach children cleanly without dangling parent pointers
    auto childrenCopy = m_children;
    for (CClientEntity* child : childrenCopy) {
        if (child) {
            child->m_parent = nullptr;
        }
    }
    m_children.clear();
    unregisterFromTable();
    if (m_ownsClientAllocatedId && m_id != INVALID_ELEMENT_ID) {
        CElementIDs::PushClientID(m_id);
        m_ownsClientAllocatedId = false;
    }
}

void CClientEntity::unregisterFromTable() {
    if (m_id != INVALID_ELEMENT_ID && CElementIDs::GetElement(m_id) == this) {
        CElementIDs::SetElement(m_id, nullptr);
    }
}

void CClientEntity::registerInTable() {
    if (m_id != INVALID_ELEMENT_ID) {
        CElementIDs::SetElement(m_id, this);
    }
}

void CClientEntity::SetID(ElementID newId) {
    if (newId == m_id) {
        return;
    }
    unregisterFromTable();
    if (m_ownsClientAllocatedId && m_id != INVALID_ELEMENT_ID) {
        CElementIDs::PushClientID(m_id);
        m_ownsClientAllocatedId = false;
    }
    m_id = newId;
    registerInTable();
}

void CClientEntity::SetParent(CClientEntity* newParent) {
    if (newParent == this || newParent == m_parent) {
        return;
    }
    if (m_parent) {
        auto& siblings = m_parent->m_children;
        siblings.erase(std::remove(siblings.begin(), siblings.end(), this), siblings.end());
    }
    m_parent = newParent;
    if (m_parent) {
        m_parent->m_children.push_back(this);
    }
}

void CClientEntity::SetElementData(const std::string& key, const std::string& value) {
    m_data[key] = value;
}

bool CClientEntity::GetElementData(const std::string& key, std::string& outValue) const {
    const auto it = m_data.find(key);
    if (it == m_data.end()) {
        return false;
    }
    outValue = it->second;
    return true;
}

bool CClientEntity::RemoveElementData(const std::string& key) {
    return m_data.erase(key) > 0;
}

bool CClientEntity::IsChildOf(const CClientEntity* ancestor) const noexcept {
    if (!ancestor) return false;
    const CClientEntity* cur = this;
    int depth = 0;
    while (cur && depth < 64) {
        if (cur == ancestor) return true;
        cur = cur->m_parent;
        ++depth;
    }
    return false;
}

namespace mta_port::client_logic {

MtaClientElementManager::MtaClientElementManager() {
    ensureElementIdsInitialized();
    reset();
}

MtaClientElementManager::~MtaClientElementManager() {
    m_owned.clear();
    m_root = nullptr;
    m_localPlayer = nullptr;
}

void MtaClientElementManager::reset() {
    m_owned.clear();
    m_root = nullptr;
    m_localPlayer = nullptr;
    m_root = createClientElement(eClientEntityType::ROOT, "root", nullptr);
}

CClientEntity* MtaClientElementManager::createElement(
    ElementID id,
    eClientEntityType type,
    const std::string& name,
    CClientEntity* parent) {
    if (id != INVALID_ELEMENT_ID) {
        if (CClientEntity* existing = findById(id)) {
            if (!name.empty()) existing->SetName(name);
            if (parent) existing->SetParent(parent);
            return existing;
        }
    }
    auto elem = std::make_unique<CClientEntity>(id, type, name);
    CClientEntity* raw = elem.get();
    if (parent) {
        raw->SetParent(parent);
    } else if (m_root && raw != m_root) {
        raw->SetParent(m_root);
    }
    m_owned.push_back(std::move(elem));
    return raw;
}

CClientEntity* MtaClientElementManager::createClientElement(
    eClientEntityType type,
    const std::string& name,
    CClientEntity* parent) {
    return createElement(INVALID_ELEMENT_ID, type, name, parent);
}

CClientEntity* MtaClientElementManager::ensureLocalPlayer(ElementID id, const std::string& nick) {
    if (!m_localPlayer) {
        m_localPlayer = createElement(id, eClientEntityType::PLAYER, nick, m_root);
    } else {
        if (id != INVALID_ELEMENT_ID) {
            m_localPlayer->SetID(id);
        }
        if (!nick.empty()) {
            m_localPlayer->SetName(nick);
        }
    }
    return m_localPlayer;
}

void MtaClientElementManager::setRootElementId(ElementID id) {
    if (m_root && id != INVALID_ELEMENT_ID) {
        m_root->SetID(id);
    }
}

bool MtaClientElementManager::destroyElement(ElementID id) {
    CClientEntity* target = findById(id);
    if (!target || target == m_root) {
        return false;
    }
    if (target == m_localPlayer) {
        m_localPlayer = nullptr;
    }
    const auto it = std::find_if(
        m_owned.begin(), m_owned.end(),
        [target](const std::unique_ptr<CClientEntity>& ptr) { return ptr.get() == target; });
    if (it == m_owned.end()) {
        return false;
    }
    m_owned.erase(it);
    return true;
}

CClientEntity* MtaClientElementManager::findById(ElementID id) const {
    return CElementIDs::GetElement(id);
}

std::vector<CClientEntity*> MtaClientElementManager::findByType(eClientEntityType type) const {
    std::vector<CClientEntity*> out;
    for (const auto& elem : m_owned) {
        if (elem && elem->GetType() == type) {
            out.push_back(elem.get());
        }
    }
    return out;
}

}  // namespace mta_port::client_logic
