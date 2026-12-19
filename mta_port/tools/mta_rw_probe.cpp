/*****************************************************************************
 *  mta_rw_probe — Utilitaire CLI de vérification du chargeur RenderWare
 *  Monte un répertoire légal GTA:SA fourni par l'utilisateur (PC ou Mobile
 *  extrait de files.zip), affiche les statistiques IMG/IDE/IPL/TexDB et teste
 *  le décodage réel des DFF et textures DXT autour d'une coordonnée San Andreas.
 *  Licence : GNU GPLv3
 *****************************************************************************/
#include "mta_port/rw_world_streamer.hpp"

#include <cstdlib>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    std::string dataDir;
    float qx = 2495.0f;
    float qy = -1686.0f;
    float qz = 13.5f;
    float radius = 120.0f;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--data-dir" && i + 1 < argc) dataDir = argv[++i];
        else if (a == "--x" && i + 1 < argc) qx = std::strtof(argv[++i], nullptr);
        else if (a == "--y" && i + 1 < argc) qy = std::strtof(argv[++i], nullptr);
        else if (a == "--z" && i + 1 < argc) qz = std::strtof(argv[++i], nullptr);
        else if (a == "--radius" && i + 1 < argc) radius = std::strtof(argv[++i], nullptr);
    }

    if (dataDir.empty()) {
        std::cerr << "Usage: mta_rw_probe --data-dir <path> [--x 2495 --y -1686 --z 13.5 --radius 120]\n";
        return 1;
    }

    mta_port::rw::RwWorldStreamer streamer;
    if (!streamer.mountUserDataDir(dataDir)) {
        std::cerr << "[FAIL] Montage RenderWare echoue : " << streamer.buildStatsJson() << "\n";
        return 2;
    }

    std::cout << "[PASS] Monde RenderWare monte : " << streamer.buildStatsJson() << "\n";
    const auto nearby = streamer.queryNearbyInstances(qx, qy, qz, radius, 64);
    std::cout << "[INFO] Instances trouvees dans un rayon de " << radius << "m autour de ("
              << qx << ", " << qy << ", " << qz << ") : " << nearby.size() << "\n";

    std::size_t meshesOk = 0;
    std::size_t texturesOk = 0;
    std::size_t totalTris = 0;

    for (const auto* inst : nearby) {
        auto mesh = streamer.loadModelMesh(inst->modelNameLower);
        if (!mesh) continue;
        ++meshesOk;
        totalTris += mesh->totalTriangleCount();
        const auto* def = streamer.world().findModelDef(inst->modelId);
        const std::string txdHint = def ? def->txdNameLower : "";
        for (const auto& sm : mesh->subMeshes) {
            if (!sm.textureNameLower.empty()) {
                auto tex = streamer.loadTextureRgba(sm.textureNameLower, txdHint);
                if (tex) ++texturesOk;
            }
        }
    }

    std::cout << "[PASS] Maillages DFF decodes : " << meshesOk
              << " (" << totalTris << " triangles), textures RGBA8888 decodees : "
              << texturesOk << "\n";
    return meshesOk > 0 ? 0 : 3;
}
