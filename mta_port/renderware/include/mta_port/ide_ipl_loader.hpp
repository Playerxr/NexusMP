/*****************************************************************************
 *  mta_port/renderware — Chargeur open-source .DAT / .IDE / .IPL (texte & bnry)
 *  Indexe toutes les définitions de modèles (objs, tobj, cars, peds) et tous
 *  les placements de carte San Andreas pour le streaming spatial par rayon.
 *  Licence : GNU GPLv3
 *****************************************************************************/
#pragma once

#include "mta_port/rw_types.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace mta_port::rw {

struct DatManifest {
    std::vector<std::string> idePaths;
    std::vector<std::string> iplPaths;
    std::vector<std::string> imgPaths;
};

class IdeIplWorld {
public:
    IdeIplWorld() = default;
    ~IdeIplWorld() = default;

    void clear();

    // Parse data/default.dat et data/gta.dat depuis la racine résolue
    bool parseDatFile(const std::filesystem::path& datPath, DatManifest& outManifest);

    // Parse un fichier .ide (objs, tobj, cars, peds)
    bool parseIdeFile(const std::filesystem::path& idePath);
    bool parseIdeText(const std::string& content);

    // Parse un fichier .ipl texte (section inst)
    bool parseTextIplFile(const std::filesystem::path& iplPath);
    bool parseTextIplString(const std::string& content);

    // Parse un flux .ipl binaire ("bnry") extrait depuis gta3.img (ex: lae2_stream0.ipl)
    bool parseBinaryIplBytes(const uint8_t* data, std::size_t size);

    const RwModelDef* findModelDef(int32_t id) const;
    const RwModelDef* findModelDefByName(const std::string& modelNameLower) const;

    // Requête spatiale triée par priorité/distance (filtre intérieurs, TOBJ jour/nuit, drawDistance)
    std::vector<const RwMapInstance*> queryInstancesNear(
        float x,
        float y,
        float z,
        float radius,
        std::size_t maxResults = 256,
        int32_t interiorFilter = 0,
        bool skipLodProxies = true,
        int gameHour = 12) const;

    std::size_t modelDefCount() const noexcept { return m_modelsById.size(); }
    std::size_t instanceCount() const noexcept { return m_instances.size(); }
    std::size_t ideFilesLoaded() const noexcept { return m_ideFilesLoaded; }
    std::size_t textIplFilesLoaded() const noexcept { return m_textIplFilesLoaded; }
    std::size_t binaryIplFilesLoaded() const noexcept { return m_binaryIplFilesLoaded; }

private:
    std::unordered_map<int32_t, RwModelDef> m_modelsById;
    std::unordered_map<std::string, int32_t> m_idByModelNameLower;
    std::vector<RwMapInstance> m_instances;
    std::size_t m_ideFilesLoaded{0};
    std::size_t m_textIplFilesLoaded{0};
    std::size_t m_binaryIplFilesLoaded{0};
};

}  // namespace mta_port::rw
