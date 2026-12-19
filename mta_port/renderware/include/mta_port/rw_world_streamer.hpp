/*****************************************************************************
 *  mta_port/renderware — Orchestrateur de streaming du monde San Andreas
 *  Monte le dossier légal fourni par l'utilisateur (PC ou Android Mobile
 *  extrait depuis files.zip), charge gta.dat / IDE / IPL (texte + binaire),
 *  indexe gta3.img / gta_int.img / player.img + texdb/, et décode à la volée
 *  les maillages DFF et textures RGBA8888 autour du joueur.
 *  Licence : GNU GPLv3
 *****************************************************************************/
#pragma once

#include "mta_port/dff_parser.hpp"
#include "mta_port/ide_ipl_loader.hpp"
#include "mta_port/ifp_loader.hpp"
#include "mta_port/img_archive.hpp"
#include "mta_port/rw_types.hpp"
#include "mta_port/texdb_reader.hpp"

#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace mta_port::rw {

class RwWorldStreamer {
public:
    RwWorldStreamer() = default;
    ~RwWorldStreamer() = default;

    RwWorldStreamer(const RwWorldStreamer&) = delete;
    RwWorldStreamer& operator=(const RwWorldStreamer&) = delete;

    // Monte la racine GTA:SA (détecte automatiquement <dir>, <dir>/files, PC & Mobile)
    bool mountUserDataDir(const std::string& userDir);
    void unmount();

    bool isMounted() const;
    RwWorldStats stats() const;
    std::string buildStatsJson() const;

    // Requête spatiale des objets du monde autour de (x, y, z)
    std::vector<const RwMapInstance*> queryNearbyInstances(
        float x, float y, float z,
        float radius = 140.0f,
        std::size_t maxResults = 160) const;

    // Charge (ou retourne depuis le cache) un modèle .dff (nom sans extension, minuscule)
    std::shared_ptr<const RwMesh> loadModelMesh(const std::string& modelNameLower);

    // Charge (ou retourne depuis le cache) une texture décodée RGBA8888 (Mobile TexDB ou PC TXD)
    std::shared_ptr<const RwRgbaTexture> loadTextureRgba(
        const std::string& textureNameLower,
        const std::string& txdHintLower = {});

    const IdeIplWorld& world() const noexcept { return m_world; }
    const IfpArchive& pedAnimations() const noexcept { return m_pedIfp; }

    // Raycast vertical exact sur la géométrie RenderWare chargée (routes, trottoirs, escaliers, ponts)
    bool queryGroundHeight(
        const std::vector<RwMapInstance>& nearbyInstances,
        float x,
        float y,
        float refZ,
        float& outGroundZ,
        float maxStepUp = 0.48f,
        bool allowDiskLoad = true);

    // Résolution de déplacement horizontal par capsule 3D multi-niveaux (glissement fluide + anti-pénétration)
    bool resolveHorizontalCapsuleMove(
        const std::vector<RwMapInstance>& nearbyInstances,
        float fromX,
        float fromY,
        float footZ,
        float desiredX,
        float desiredY,
        float radius,
        float& outX,
        float& outY) const;

    // Raycast horizontal anti-traversée de murs/façades (conservé pour compatibilité)
    bool isHorizontalMoveBlocked(
        const std::vector<RwMapInstance>& nearbyInstances,
        float fromX,
        float fromY,
        float footZ,
        float toX,
        float toY,
        float radius = 0.38f);

    // Raycast 3D générique sur segment [orig -> target] (utilisé par le Spring Arm caméra).
    // Utilise uniquement les maillages déjà en cache RAM afin de ne jamais bloquer le thread GL.
    bool raycastWorldSegment(
        const std::vector<RwMapInstance>& nearbyInstances,
        float ox, float oy, float oz,
        float tx, float ty, float tz,
        float& outHitDistance) const;

private:
    bool readFromAnyImg(const std::string& entryNameLower, std::vector<uint8_t>& outBytes) const;
    std::shared_ptr<const RwMesh> findCachedMesh(const std::string& modelNameLower) const;

    mutable std::mutex m_mutex;
    RwWorldStats m_stats{};
    IdeIplWorld m_world;
    IfpArchive m_pedIfp;
    std::vector<std::unique_ptr<ImgArchive>> m_imgArchives;
    std::vector<std::unique_ptr<MobileTexDb>> m_texDbs;

    // Caches bornés en RAM mobile
    std::unordered_map<std::string, std::shared_ptr<const RwMesh>> m_meshCache;
    std::unordered_map<std::string, std::shared_ptr<const RwRgbaTexture>> m_texCache;
};

}  // namespace mta_port::rw
