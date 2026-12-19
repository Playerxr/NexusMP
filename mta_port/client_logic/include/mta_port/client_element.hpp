/*****************************************************************************
 *  mta_port/client_logic — CClientEntity & Arbre d'Éléments Client MTA:SA
 *  S'enregistre directement dans le véritable tableau CElementIDs de
 *  upstream/mtasa-blue/Client/mods/deathmatch/logic/CElementArray.cpp.
 *  Licence : GNU GPLv3
 *****************************************************************************/
#pragma once

#ifndef SHARED_UTIL_WITH_FAST_HASH_MAP
    #define SHARED_UTIL_WITH_FAST_HASH_MAP 1
#endif

#include <SharedUtil.h>
#include <Common.h>
#include <CVector.h>
#include <CElementArray.h>

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

// Type d'entité client aligné sur upstream/mtasa-blue/Client/mods/deathmatch/logic/CClientGame.h
enum class eClientEntityType : unsigned char {
    DUMMY = 0,
    PLAYER = 1,
    VEHICLE = 2,
    OBJECT = 3,
    MARKER = 4,
    BLIP = 5,
    PICKUP = 6,
    RADAR_AREA = 7,
    TEAM = 13,
    PED = 14,
    COLSHAPE = 15,
    WATER = 17,
    WEAPON = 18,
    ROOT = 21,
    UNKNOWN = 22,
    BUILDING = 23,
    RESOURCE = 250
};

const char* ClientEntityTypeToString(eClientEntityType type);

/**
 * Définition concrète portable de `class CClientEntity` (déclarée forward dans
 * upstream/mtasa-blue/Client/mods/deathmatch/logic/CElementArray.h).
 * Aucune dépendance Win32 / Direct3D9 : compilable Linux & Android ARM64.
 */
class CClientEntity {
public:
    CClientEntity(ElementID id, eClientEntityType type, std::string name = {});
    ~CClientEntity();

    CClientEntity(const CClientEntity&) = delete;
    CClientEntity& operator=(const CClientEntity&) = delete;

    ElementID GetID() const noexcept { return m_id; }
    void SetID(ElementID newId);

    eClientEntityType GetType() const noexcept { return m_type; }
    const char* GetTypeName() const noexcept { return ClientEntityTypeToString(m_type); }

    const std::string& GetName() const noexcept { return m_name; }
    void SetName(std::string name) { m_name = std::move(name); }

    CClientEntity* GetParent() const noexcept { return m_parent; }
    void SetParent(CClientEntity* newParent);
    const std::vector<CClientEntity*>& GetChildren() const noexcept { return m_children; }

    const CVector& GetPosition() const noexcept { return m_position; }
    void SetPosition(const CVector& pos) noexcept { m_position = pos; }

    const CVector& GetRotation() const noexcept { return m_rotation; }
    void SetRotation(const CVector& rot) noexcept { m_rotation = rot; }

    unsigned char GetInterior() const noexcept { return m_interior; }
    void SetInterior(unsigned char interior) noexcept { m_interior = interior; }

    unsigned short GetDimension() const noexcept { return m_dimension; }
    void SetDimension(unsigned short dimension) noexcept { m_dimension = dimension; }

    unsigned short GetModel() const noexcept { return m_model; }
    void SetModel(unsigned short model) noexcept { m_model = model; }

    float GetHealth() const noexcept { return m_health; }
    void SetHealth(float hp) noexcept { m_health = hp; }

    float GetArmor() const noexcept { return m_armor; }
    void SetArmor(float armor) noexcept { m_armor = armor; }

    unsigned char GetSyncTimeContext() const noexcept { return m_syncTimeContext; }
    void SetSyncTimeContext(unsigned char ctx) noexcept { m_syncTimeContext = ctx; }

    void SetPrimaryColor(unsigned char r, unsigned char g, unsigned char b) noexcept {
        m_colorR = r; m_colorG = g; m_colorB = b;
    }
    unsigned char GetColorR() const noexcept { return m_colorR; }
    unsigned char GetColorG() const noexcept { return m_colorG; }
    unsigned char GetColorB() const noexcept { return m_colorB; }

    void SetElementData(const std::string& key, const std::string& value);
    bool GetElementData(const std::string& key, std::string& outValue) const;
    bool RemoveElementData(const std::string& key);
    const std::unordered_map<std::string, std::string>& GetAllElementData() const noexcept { return m_data; }

    bool IsChildOf(const CClientEntity* ancestor) const noexcept;

private:
    void unregisterFromTable();
    void registerInTable();

    ElementID m_id{INVALID_ELEMENT_ID};
    bool m_ownsClientAllocatedId{false};
    eClientEntityType m_type{eClientEntityType::UNKNOWN};
    std::string m_name;
    CClientEntity* m_parent{nullptr};
    std::vector<CClientEntity*> m_children;
    CVector m_position{0.0f, 0.0f, 0.0f};
    CVector m_rotation{0.0f, 0.0f, 0.0f};
    unsigned char m_interior{0};
    unsigned short m_dimension{0};
    unsigned short m_model{0};
    float m_health{100.0f};
    float m_armor{0.0f};
    unsigned char m_syncTimeContext{1};
    unsigned char m_colorR{255};
    unsigned char m_colorG{255};
    unsigned char m_colorB{255};
    std::unordered_map<std::string, std::string> m_data;
};

namespace mta_port::client_logic {

class MtaClientElementManager {
public:
    MtaClientElementManager();
    ~MtaClientElementManager();

    void reset();

    CClientEntity* rootElement() const noexcept { return m_root; }
    CClientEntity* localPlayer() const noexcept { return m_localPlayer; }

    CClientEntity* createElement(
        ElementID id,
        eClientEntityType type,
        const std::string& name = {},
        CClientEntity* parent = nullptr);

    CClientEntity* createClientElement(
        eClientEntityType type,
        const std::string& name = {},
        CClientEntity* parent = nullptr);

    CClientEntity* ensureLocalPlayer(ElementID id, const std::string& nick);
    void setRootElementId(ElementID id);

    bool destroyElement(ElementID id);
    CClientEntity* findById(ElementID id) const;
    std::vector<CClientEntity*> findByType(eClientEntityType type) const;
    std::size_t count() const noexcept { return m_owned.size(); }

private:
    std::vector<std::unique_ptr<CClientEntity>> m_owned;
    CClientEntity* m_root{nullptr};
    CClientEntity* m_localPlayer{nullptr};
};

}  // namespace mta_port::client_logic
