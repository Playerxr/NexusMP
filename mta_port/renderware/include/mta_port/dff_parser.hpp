/*****************************************************************************
 *  mta_port/renderware — Parseur open-source RenderWare 3.6 DFF (Clump)
 *  Supporte les DEUX formats GTA:SA :
 *    1) Mobile OpenGL ES Native Data (rpGEOMETRYNATIVE + 0x0510 + 0x050E u16)
 *    2) Standard PC Geometry (0x000F Struct + 0x050E u32)
 *  Produit un RwMesh unifié (sommets, normales, UVs, couleurs, sous-maillages
 *  triangulés par matériau + nom de texture) prêt pour OpenGL ES 3.0.
 *  Licence : GNU GPLv3
 *****************************************************************************/
#pragma once

#include "mta_port/rw_types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

namespace mta_port::rw {

class DffParser {
public:
    static bool parseClump(
        const uint8_t* data,
        std::size_t size,
        const std::string& modelName,
        RwMesh& outMesh);
};

}  // namespace mta_port::rw
