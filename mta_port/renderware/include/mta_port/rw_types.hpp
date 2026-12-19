/*****************************************************************************
 *  mta_port/renderware — Types ouverts (GNU GPLv3) pour le chargement des
 *  formats RenderWare 3.6 (IMG v2, IDE, IPL texte/binaire, DFF PC & Mobile
 *  Native, TexDB Mobile DXT & TXD PC).
 *  Aucune ressource propriétaire incluse : lecture uniquement depuis les
 *  fichiers fournis localement par l'utilisateur.
 *****************************************************************************/
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace mta_port::rw {

struct RwImgEntry {
    std::string nameLower;
    std::string originalName;
    uint32_t offsetSectors{0};
    uint16_t streamingSizeSectors{0};
    uint16_t archiveSizeSectors{0};
    int archiveIndex{0};
};

enum class RwModelKind : uint8_t {
    OBJECT = 0,
    TIMED_OBJECT = 1,
    VEHICLE = 2,
    PED = 3
};

struct RwModelDef {
    int32_t id{0};
    std::string modelName;      // nom logique sans .dff (ex: "infernus")
    std::string modelNameLower; // minuscule pour lookup O(1)
    std::string txdName;
    std::string txdNameLower;
    float drawDistance{100.0f};
    uint32_t flags{0};
    RwModelKind kind{RwModelKind::OBJECT};
    int8_t timeOn{-1};          // TOBJ : heure d'apparition (0-23), -1 si permanent
    int8_t timeOff{-1};         // TOBJ : heure de disparition (0-23), -1 si permanent

    bool isActiveAtHour(int hour) const noexcept {
        if (kind != RwModelKind::TIMED_OBJECT || timeOn < 0 || timeOff < 0) {
            return true;
        }
        const int h = ((hour % 24) + 24) % 24;
        if (timeOn < timeOff) {
            return h >= timeOn && h < timeOff;
        }
        if (timeOn > timeOff) {
            return h >= timeOn || h < timeOff;
        }
        return true;
    }
};

struct RwMapInstance {
    int32_t modelId{0};
    std::string modelNameLower;
    int32_t interior{0};
    float posX{0.0f};
    float posY{0.0f};
    float posZ{0.0f};
    float rotX{0.0f};
    float rotY{0.0f};
    float rotZ{0.0f};
    float rotW{1.0f};
    int32_t lodIndex{-1};
    bool fromBinaryIpl{false};
};

struct RwVertex {
    float px{0.0f}, py{0.0f}, pz{0.0f};
    float nx{0.0f}, ny{0.0f}, nz{1.0f};
    float u{0.0f}, v{0.0f};
    uint8_t r{255}, g{255}, b{255}, a{255};
};

struct RwSubMesh {
    int materialIndex{0};
    std::string textureName;
    std::string textureNameLower;
    std::array<uint8_t, 4> diffuse{255, 255, 255, 255};
    std::vector<uint32_t> indices;  // liste de triangles (multiple de 3)
};

struct RwMesh {
    std::string modelName;
    std::vector<RwVertex> vertices;
    std::vector<RwSubMesh> subMeshes;
    std::array<float, 3> boundCenter{0.0f, 0.0f, 0.0f};
    float boundRadius{1.0f};
    bool isMobileNative{false};

    std::size_t totalTriangleCount() const noexcept {
        std::size_t sum = 0;
        for (const auto& sm : subMeshes) {
            sum += sm.indices.size() / 3u;
        }
        return sum;
    }
};

struct RwRgbaTexture {
    std::string name;
    uint32_t width{0};
    uint32_t height{0};
    bool hasAlpha{false};
    std::vector<uint8_t> rgba;  // width * height * 4 octets (RGBA8888)
};

struct RwWorldStats {
    bool loaded{false};
    std::string resolvedDataRoot;
    bool isMobileLayout{false};
    std::size_t imgArchivesLoaded{0};
    std::size_t totalImgEntries{0};
    std::size_t ideFilesLoaded{0};
    std::size_t modelDefsCount{0};
    std::size_t textIplFilesLoaded{0};
    std::size_t binaryIplFilesLoaded{0};
    std::size_t totalMapInstances{0};
    std::size_t texDbDatabasesLoaded{0};
    std::size_t texDbTexturesIndexed{0};
    std::size_t cachedMeshes{0};
    std::size_t cachedTextures{0};
    std::string lastError;
};

}  // namespace mta_port::rw
