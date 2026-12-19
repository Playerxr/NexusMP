/*****************************************************************************
 *  mta_port/renderware — Implémentation de RwWorldStreamer
 *  Licence : GNU GPLv3
 *****************************************************************************/
#include "mta_port/rw_world_streamer.hpp"
#include "mta_port/rw_path_util.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace mta_port::rw {

namespace {

constexpr std::size_t kMaxCachedMeshes = 768u;
constexpr std::size_t kMaxCachedTextures = 1024u;

std::string escapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) >= 0x20u) out += c;
                break;
        }
    }
    return out;
}

}  // namespace

void RwWorldStreamer::unmount() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_meshCache.clear();
    m_texCache.clear();
    m_texDbs.clear();
    m_imgArchives.clear();
    m_pedIfp.clear();
    m_world.clear();
    m_stats = RwWorldStats{};
}

bool RwWorldStreamer::mountUserDataDir(const std::string& userDir) {
    unmount();

    namespace fs = std::filesystem;
    const fs::path root = detectGtaDataRoot(fs::path(userDir));
    if (root.empty()) {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_stats.lastError = "Aucun data/gta.dat trouve dans '" + userDir + "' (ni dans sous-dossier files/)";
        return false;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    m_stats.resolvedDataRoot = root.string();

    // 1. Ouvre les archives IMG v2 (Mobile texdb/*.img puis PC models/*.img)
    const std::vector<std::string> candidateImgs = {
        "texdb/gta3.img",
        "texdb/gta_int.img",
        "texdb/player.img",
        "models/gta3.img",
        "models/gta_int.img",
        "models/player.img"
    };

    for (const auto& rel : candidateImgs) {
        const fs::path imgPath = resolveCaseInsensitivePath(root, rel);
        if (imgPath.empty()) {
            continue;
        }
        auto img = std::make_unique<ImgArchive>();
        if (img->open(imgPath, static_cast<int>(m_imgArchives.size()))) {
            if (rel.rfind("texdb/", 0) == 0) {
                m_stats.isMobileLayout = true;
            }
            m_stats.totalImgEntries += img->entryCount();
            m_imgArchives.push_back(std::move(img));
        }
    }
    m_stats.imgArchivesLoaded = m_imgArchives.size();

    // 2. Ouvre les bases de textures Mobile TexDB (texdb/gta3, gta_int, txd, mobile)
    const std::vector<std::string> texDbNames = {"gta3", "gta_int", "txd", "mobile"};
    for (const auto& dbName : texDbNames) {
        const fs::path dbDir = resolveCaseInsensitivePath(root, "texdb/" + dbName);
        if (dbDir.empty()) {
            continue;
        }
        auto db = std::make_unique<MobileTexDb>();
        if (db->open(dbDir, dbName)) {
            m_stats.isMobileLayout = true;
            m_stats.texDbTexturesIndexed += db->textureCount();
            m_texDbs.push_back(std::move(db));
        }
    }
    m_stats.texDbDatabasesLoaded = m_texDbs.size();

    // 3. Parse data/default.dat + data/gta.dat -> tous les .IDE et .IPL texte
    DatManifest manifest{};
    const fs::path defaultDat = resolveCaseInsensitivePath(root, "data/default.dat");
    if (!defaultDat.empty()) {
        m_world.parseDatFile(defaultDat, manifest);
    }
    const fs::path gtaDat = resolveCaseInsensitivePath(root, "data/gta.dat");
    if (!gtaDat.empty()) {
        m_world.parseDatFile(gtaDat, manifest);
    }

    // Charge aussi data/vehicles.ide et data/peds.ide s'ils existent hors manifeste
    manifest.idePaths.push_back("data/vehicles.ide");
    manifest.idePaths.push_back("data/peds.ide");

    for (const auto& relIde : manifest.idePaths) {
        const fs::path p = resolveCaseInsensitivePath(root, relIde);
        if (!p.empty()) {
            m_world.parseIdeFile(p);
        }
    }

    for (const auto& relIpl : manifest.iplPaths) {
        const fs::path p = resolveCaseInsensitivePath(root, relIpl);
        if (!p.empty()) {
            m_world.parseTextIplFile(p);
        }
    }

    // 4. Charge tous les flux .IPL binaires ("bnry") embarqués dans gta3.img / gta_int.img
    std::vector<uint8_t> iplBuf;
    for (const auto& img : m_imgArchives) {
        const auto binIpls = img->listEntriesWithExtension(".ipl");
        for (const auto& entryName : binIpls) {
            if (img->readEntryBytes(entryName, iplBuf)) {
                m_world.parseBinaryIplBytes(iplBuf.data(), iplBuf.size());
            }
        }
    }

    // 5. Charge les animations de personnages GTA:SA (anim/ped.ifp — format ANP3)
    const fs::path pedIfpPath = resolveCaseInsensitivePath(root, "anim/ped.ifp");
    if (!pedIfpPath.empty() && m_pedIfp.loadFile(pedIfpPath)) {
        m_stats.ifpAnimationsLoaded = m_pedIfp.animationCount();
    }

    m_stats.ideFilesLoaded = m_world.ideFilesLoaded();
    m_stats.modelDefsCount = m_world.modelDefCount();
    m_stats.textIplFilesLoaded = m_world.textIplFilesLoaded();
    m_stats.binaryIplFilesLoaded = m_world.binaryIplFilesLoaded();
    m_stats.totalMapInstances = m_world.instanceCount();
    m_stats.loaded = (m_stats.imgArchivesLoaded > 0 && m_stats.modelDefsCount > 0);
    if (!m_stats.loaded) {
        m_stats.lastError = "Archives IMG ou definitions IDE insuffisantes dans '" + root.string() + "'";
    }
    return m_stats.loaded;
}

bool RwWorldStreamer::isMounted() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_stats.loaded;
}

RwWorldStats RwWorldStreamer::stats() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    RwWorldStats copy = m_stats;
    copy.cachedMeshes = m_meshCache.size();
    copy.cachedTextures = m_texCache.size();
    return copy;
}

std::string RwWorldStreamer::buildStatsJson() const {
    const RwWorldStats s = stats();
    std::ostringstream os;
    os << "{"
       << "\"loaded\":" << (s.loaded ? "true" : "false") << ","
       << "\"resolved_root\":\"" << escapeJson(s.resolvedDataRoot) << "\","
       << "\"mobile_layout\":" << (s.isMobileLayout ? "true" : "false") << ","
       << "\"img_archives\":" << s.imgArchivesLoaded << ","
       << "\"img_entries\":" << s.totalImgEntries << ","
       << "\"ide_files\":" << s.ideFilesLoaded << ","
       << "\"model_defs\":" << s.modelDefsCount << ","
       << "\"text_ipl_files\":" << s.textIplFilesLoaded << ","
       << "\"binary_ipl_files\":" << s.binaryIplFilesLoaded << ","
       << "\"map_instances\":" << s.totalMapInstances << ","
       << "\"texdb_databases\":" << s.texDbDatabasesLoaded << ","
       << "\"texdb_textures\":" << s.texDbTexturesIndexed << ","
       << "\"ifp_animations\":" << s.ifpAnimationsLoaded << ","
       << "\"cached_meshes\":" << s.cachedMeshes << ","
       << "\"cached_textures\":" << s.cachedTextures << ","
       << "\"last_error\":\"" << escapeJson(s.lastError) << "\""
       << "}";
    return os.str();
}

std::vector<const RwMapInstance*> RwWorldStreamer::queryNearbyInstances(
    float x, float y, float z,
    float radius,
    std::size_t maxResults) const {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_stats.loaded) {
        return {};
    }
    return m_world.queryInstancesNear(x, y, z, radius, maxResults, 0, true);
}

bool RwWorldStreamer::readFromAnyImg(const std::string& entryNameLower, std::vector<uint8_t>& outBytes) const {
    for (const auto& img : m_imgArchives) {
        if (img->readEntryBytes(entryNameLower, outBytes)) {
            return true;
        }
    }
    return false;
}

std::shared_ptr<const RwMesh> RwWorldStreamer::findCachedMesh(const std::string& modelNameLower) const {
    if (modelNameLower.empty()) {
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_meshCache.find(modelNameLower);
    return (it != m_meshCache.end()) ? it->second : nullptr;
}

std::shared_ptr<const RwMesh> RwWorldStreamer::loadModelMesh(const std::string& modelNameLower) {
    const std::string key = toLowerAscii(modelNameLower);
    if (key.empty()) {
        return nullptr;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_meshCache.find(key);
    if (it != m_meshCache.end()) {
        return it->second;
    }

    std::vector<uint8_t> dffBytes;
    const std::string dffFile = (key.size() > 4 && key.compare(key.size() - 4, 4, ".dff") == 0)
        ? key
        : (key + ".dff");

    if (!readFromAnyImg(dffFile, dffBytes)) {
        m_meshCache[key] = nullptr;
        return nullptr;
    }

    auto mesh = std::make_shared<RwMesh>();
    if (!DffParser::parseClump(dffBytes.data(), dffBytes.size(), key, *mesh)) {
        m_meshCache[key] = nullptr;
        return nullptr;
    }

    if (m_meshCache.size() >= kMaxCachedMeshes) {
        m_meshCache.clear();
    }
    m_meshCache[key] = mesh;
    return mesh;
}

std::shared_ptr<const RwRgbaTexture> RwWorldStreamer::loadTextureRgba(
    const std::string& textureNameLower,
    const std::string& txdHintLower) {
    const std::string key = toLowerAscii(textureNameLower);
    if (key.empty()) {
        return nullptr;
    }

    std::lock_guard<std::mutex> lock(m_mutex);
    const auto it = m_texCache.find(key);
    if (it != m_texCache.end()) {
        return it->second;
    }

    // 1. Recherche directe dans les bases Mobile TexDB (texdb/gta3, gta_int, txd, mobile)
    for (const auto& db : m_texDbs) {
        if (db->hasTexture(key)) {
            auto tex = std::make_shared<RwRgbaTexture>();
            if (db->loadTextureRgba(key, *tex)) {
                if (m_texCache.size() >= kMaxCachedTextures) {
                    m_texCache.clear();
                }
                m_texCache[key] = tex;
                return tex;
            }
        }
    }

    // 2. Fallback PC : lit <txdHint>.txd depuis gta3.img et met en cache toutes ses textures
    if (!txdHintLower.empty()) {
        std::vector<uint8_t> txdBytes;
        const std::string txdFile = toLowerAscii(txdHintLower) + ".txd";
        if (readFromAnyImg(txdFile, txdBytes)) {
            std::vector<RwRgbaTexture> parsed;
            if (parsePcTxdBytes(txdBytes.data(), txdBytes.size(), parsed)) {
                std::shared_ptr<const RwRgbaTexture> matched;
                for (auto& pt : parsed) {
                    const std::string pk = toLowerAscii(pt.name);
                    auto sp = std::make_shared<RwRgbaTexture>(std::move(pt));
                    if (m_texCache.size() >= kMaxCachedTextures) {
                        m_texCache.clear();
                    }
                    m_texCache[pk] = sp;
                    if (pk == key) {
                        matched = sp;
                    }
                }
                if (matched) {
                    return matched;
                }
            }
        }
    }

    m_texCache[key] = nullptr;
    return nullptr;
}

namespace {

// Construit la matrice de rotation 3x3 (colonnes r0, r1, r2) depuis le quaternion IPL conjugué
void buildInstanceRotation3x3(const RwMapInstance& inst, float R[9]) {
    float qx = -inst.rotX;
    float qy = -inst.rotY;
    float qz = -inst.rotZ;
    float qw = inst.rotW;
    const float qlen = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
    if (qlen > 1e-5f) {
        qx /= qlen; qy /= qlen; qz /= qlen; qw /= qlen;
    } else {
        qx = qy = qz = 0.0f; qw = 1.0f;
    }
    const float xx = qx * qx, yy = qy * qy, zz = qz * qz;
    const float xy = qx * qy, xz = qx * qz, yz = qy * qz;
    const float wx = qw * qx, wy = qw * qy, wz = qw * qz;
    // Column-major 3x3: col0 = (R[0],R[1],R[2]), col1 = (R[3],R[4],R[5]), col2 = (R[6],R[7],R[8])
    R[0] = 1.0f - 2.0f * (yy + zz);
    R[1] = 2.0f * (xy + wz);
    R[2] = 2.0f * (xz - wy);
    R[3] = 2.0f * (xy - wz);
    R[4] = 1.0f - 2.0f * (xx + zz);
    R[5] = 2.0f * (yz + wx);
    R[6] = 2.0f * (xz + wy);
    R[7] = 2.0f * (yz - wx);
    R[8] = 1.0f - 2.0f * (xx + yy);
}

bool rayTriangleIntersect(
    float ox, float oy, float oz,
    float dx, float dy, float dz,
    const RwVertex& v0,
    const RwVertex& v1,
    const RwVertex& v2,
    float& outT,
    float& outNx,
    float& outNy,
    float& outNz) {
    const float e1x = v1.px - v0.px, e1y = v1.py - v0.py, e1z = v1.pz - v0.pz;
    const float e2x = v2.px - v0.px, e2y = v2.py - v0.py, e2z = v2.pz - v0.pz;

    const float px = dy * e2z - dz * e2y;
    const float py = dz * e2x - dx * e2z;
    const float pz = dx * e2y - dy * e2x;
    const float det = e1x * px + e1y * py + e1z * pz;
    if (std::abs(det) < 1e-6f) {
        return false;
    }
    const float invDet = 1.0f / det;

    const float tx = ox - v0.px, ty = oy - v0.py, tz = oz - v0.pz;
    const float u = (tx * px + ty * py + tz * pz) * invDet;
    if (u < -0.001f || u > 1.001f) {
        return false;
    }

    const float qx = ty * e1z - tz * e1y;
    const float qy = tz * e1x - tx * e1z;
    const float qz = tx * e1y - ty * e1x;
    const float v = (dx * qx + dy * qy + dz * qz) * invDet;
    if (v < -0.001f || u + v > 1.001f) {
        return false;
    }

    const float t = (e2x * qx + e2y * qy + e2z * qz) * invDet;
    if (t < 0.0f) {
        return false;
    }

    outT = t;
    const float nx = e1y * e2z - e1z * e2y;
    const float ny = e1z * e2x - e1x * e2z;
    const float nz = e1x * e2y - e1y * e2x;
    const float nlen = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (nlen > 1e-6f) {
        outNx = nx / nlen; outNy = ny / nlen; outNz = nz / nlen;
    } else {
        outNx = 0.0f; outNy = 0.0f; outNz = 1.0f;
    }
    return true;
}

// Point le plus proche sur un triangle 3D (algorithme Voronoi exact d'Ericson — faces, arêtes et sommets)
void closestPointOnTriangle(
    float px, float py, float pz,
    const RwVertex& a,
    const RwVertex& b,
    const RwVertex& c,
    float& qx, float& qy, float& qz) {
    const float abx = b.px - a.px, aby = b.py - a.py, abz = b.pz - a.pz;
    const float acx = c.px - a.px, acy = c.py - a.py, acz = c.pz - a.pz;
    const float apx = px - a.px, apy = py - a.py, apz = pz - a.pz;
    const float d1 = abx * apx + aby * apy + abz * apz;
    const float d2 = acx * apx + acy * apy + acz * apz;
    if (d1 <= 0.0f && d2 <= 0.0f) {
        qx = a.px; qy = a.py; qz = a.pz;
        return;
    }

    const float bpx = px - b.px, bpy = py - b.py, bpz = pz - b.pz;
    const float d3 = abx * bpx + aby * bpy + abz * bpz;
    const float d4 = acx * bpx + acy * bpy + acz * bpz;
    if (d3 >= 0.0f && d4 <= d3) {
        qx = b.px; qy = b.py; qz = b.pz;
        return;
    }

    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        const float denom = d1 - d3;
        const float v = (denom > 1e-8f) ? (d1 / denom) : 0.0f;
        qx = a.px + v * abx; qy = a.py + v * aby; qz = a.pz + v * abz;
        return;
    }

    const float cpx = px - c.px, cpy = py - c.py, cpz = pz - c.pz;
    const float d5 = abx * cpx + aby * cpy + abz * cpz;
    const float d6 = acx * cpx + acy * cpy + acz * cpz;
    if (d6 >= 0.0f && d5 <= d6) {
        qx = c.px; qy = c.py; qz = c.pz;
        return;
    }

    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        const float denom = d2 - d6;
        const float w = (denom > 1e-8f) ? (d2 / denom) : 0.0f;
        qx = a.px + w * acx; qy = a.py + w * acy; qz = a.pz + w * acz;
        return;
    }

    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        const float denom = (d4 - d3) + (d5 - d6);
        const float w = (denom > 1e-8f) ? ((d4 - d3) / denom) : 0.0f;
        qx = b.px + w * (c.px - b.px);
        qy = b.py + w * (c.py - b.py);
        qz = b.pz + w * (c.pz - b.pz);
        return;
    }

    const float denom = va + vb + vc;
    if (denom <= 1e-8f) {
        qx = a.px; qy = a.py; qz = a.pz;
        return;
    }
    const float invDenom = 1.0f / denom;
    const float v = vb * invDenom;
    const float w = vc * invDenom;
    qx = a.px + abx * v + acx * w;
    qy = a.py + aby * v + acy * w;
    qz = a.pz + abz * v + acz * w;
}

bool containsAnyToken(const std::string& haystack, std::initializer_list<const char*> needles) {
    for (const char* n : needles) {
        if (haystack.find(n) != std::string::npos) {
            return true;
        }
    }
    return false;
}

// Arbres solides dont le tronc reste bloquant en collision (palmiers, chênes, pins, cèdres, etc.)
bool isSolidTreeModelName(const std::string& nameLower) {
    return containsAnyToken(nameLower, {
        "tree", "palm", "pine", "cedar", "cypress", "oak", "elm", "birch",
        "fir", "spruce", "redwood", "sequoia", "willow", "trunk", "stump",
        "cactus", "deadwood", "eucalyp", "joshua", "sjmpalm", "vgs_palm",
        "sm_veg_tree", "veg_palm", "gtatree"
    });
}

// Broussailles, buissons, fougères, agaves, plantes basses et haies traversables (hors arbres et bâtiments)
bool isNonSolidBrushModelName(const std::string& nameLower) {
    if (nameLower.empty() || isSolidTreeModelName(nameLower)) {
        return false;
    }
    if (containsAnyToken(nameLower, {
            "shop", "store", "house", "bldg", "build", "wall", "fence",
            "power", "chem", "factory", "bridge", "road", "ground", "gate"
        })) {
        return false;
    }
    return containsAnyToken(nameLower, {
        "bush", "shrub", "fern", "weed", "agave", "yucca", "aloe",
        "ivy", "vine", "bramble", "briar", "scrub", "hedge", "flower",
        "flw", "foliage", "pplant", "kmb_plant", "cj_plant", "sand_plant",
        "veg_plant", "pot_plant", "plant_", "reed", "kelp", "moss",
        "sage", "veg_v", "veg_p", "veg_b", "veg_f", "veg_i", "veg_g",
        "veg_w", "sm_veg", "genveg", "vgs_veg", "des_bush", "new_bush"
    });
}

// Sous-maillages purement feuillage/broussaille (feuilles basses d'arbres ou buissons intégrés).
// Préserve toujours les troncs (bark/trunk/wood) et les terrains/pelouses (grass/lawn/ground).
bool isFoliageSubMeshTexture(const std::string& texLower) {
    if (texLower.empty()) {
        return false;
    }
    if (containsAnyToken(texLower, {
            "bark", "trunk", "wood", "stump", "ground", "lawn", "turf",
            "grass", "wall", "brick", "conc", "road", "asph", "sand",
            "dirt", "rock", "stone", "metal", "wood"
        })) {
        return false;
    }
    return containsAnyToken(texLower, {
        "bush", "shrub", "fern", "weed", "agave", "yucca", "aloe",
        "ivy", "vine", "leaf", "leaves", "frond", "foliage", "flower",
        "bramble", "hedge", "pplant", "bch_", "newtreeleaves", "kb_ivy",
        "sm_agave", "veg_leaf"
    });
}

}  // namespace

bool RwWorldStreamer::queryGroundHeight(
    const std::vector<RwMapInstance>& nearbyInstances,
    float x,
    float y,
    float refZ,
    float& outGroundZ,
    float maxStepUp,
    bool allowDiskLoad) {
    const float clampedStepUp = std::clamp(maxStepUp, 0.05f, 6.0f);
    const float rayOrigZ = refZ + std::max(0.45f, clampedStepUp + 0.18f);
    constexpr float kMaxRayDepth = 22.0f;

    auto probePoint = [&](float px, float py, bool diskFallback, float& bestZ) -> bool {
        bool found = false;
        bestZ = -1e9f;

        for (const auto& inst : nearbyInstances) {
            if (isNonSolidBrushModelName(inst.modelNameLower)) {
                continue;
            }
            auto mesh = findCachedMesh(inst.modelNameLower);
            if (!mesh && diskFallback) {
                const float pdx = inst.posX - px;
                const float pdy = inst.posY - py;
                if (pdx * pdx + pdy * pdy <= 140.0f * 140.0f) {
                    mesh = loadModelMesh(inst.modelNameLower);
                }
            }
            if (!mesh || mesh->vertices.empty() || mesh->subMeshes.empty()) {
                continue;
            }

            float R[9];
            buildInstanceRotation3x3(inst, R);

            // Broadphase sphère englobante en coordonnées monde (fonctionne aussi pour les très grands bâtiments > 100m)
            const float wbx = inst.posX + R[0] * mesh->boundCenter[0] + R[3] * mesh->boundCenter[1] + R[6] * mesh->boundCenter[2];
            const float wby = inst.posY + R[1] * mesh->boundCenter[0] + R[4] * mesh->boundCenter[1] + R[7] * mesh->boundCenter[2];
            const float rad = mesh->boundRadius + 1.2f;
            const float bdx = wbx - px;
            const float bdy = wby - py;
            if (bdx * bdx + bdy * bdy > rad * rad) {
                continue;
            }

            // Transforme origine (px, py, rayOrigZ) et direction (0, 0, -1) dans l'espace local du maillage
            const float rx = px - inst.posX;
            const float ry = py - inst.posY;
            const float rz = rayOrigZ - inst.posZ;
            const float lox = R[0] * rx + R[1] * ry + R[2] * rz;
            const float loy = R[3] * rx + R[4] * ry + R[5] * rz;
            const float loz = R[6] * rx + R[7] * ry + R[8] * rz;
            const float ldx = -R[2];
            const float ldy = -R[5];
            const float ldz = -R[8];

            const auto& verts = mesh->vertices;
            for (const auto& sm : mesh->subMeshes) {
                if (isFoliageSubMeshTexture(sm.textureNameLower)) {
                    continue;
                }
                const auto& idx = sm.indices;
                for (std::size_t i = 0; i + 2u < idx.size(); i += 3u) {
                    float t = 0.0f, lnx = 0.0f, lny = 0.0f, lnz = 1.0f;
                    if (!rayTriangleIntersect(
                            lox, loy, loz, ldx, ldy, ldz,
                            verts[idx[i]], verts[idx[i + 1u]], verts[idx[i + 2u]],
                            t, lnx, lny, lnz)) {
                        continue;
                    }
                    if (t > kMaxRayDepth) {
                        continue;
                    }
                    // Normale monde Z : rejette les parois quasi-verticales, accepte sols/trottoirs/escaliers/pentes
                    const float wnz = R[2] * lnx + R[5] * lny + R[8] * lnz;
                    if (std::abs(wnz) < 0.60f) {
                        continue;
                    }
                    const float hitZ = rayOrigZ - t;
                    if (hitZ <= refZ + clampedStepUp && hitZ > bestZ) {
                        bestZ = hitZ;
                        found = true;
                    }
                }
            }
        }
        return found;
    };

    float bestGroundZ = -1e9f;
    if (probePoint(x, y, false, bestGroundZ)) {
        outGroundZ = bestGroundZ;
        return true;
    }

    // Résilience aux micro-fissures entre 2 tuiles de route : sonde 4 points périphériques du pied (±16 cm)
    static constexpr float kFootOffsets[4][2] = {
        { 0.16f,  0.0f},
        {-0.16f,  0.0f},
        { 0.0f,  0.16f},
        { 0.0f, -0.16f}
    };
    bool anyFoot = false;
    float bestFootZ = -1e9f;
    for (const auto& off : kFootOffsets) {
        float gz = -1e9f;
        if (probePoint(x + off[0], y + off[1], false, gz)) {
            if (!anyFoot || gz > bestFootZ) {
                bestFootZ = gz;
                anyFoot = true;
            }
        }
    }
    if (anyFoot) {
        outGroundZ = bestFootZ;
        return true;
    }

    // Dernier recours (téléportation / tuile tout juste streamée) : charge les DFF proches depuis le disque
    if (allowDiskLoad && probePoint(x, y, true, bestGroundZ)) {
        outGroundZ = bestGroundZ;
        return true;
    }
    return false;
}

bool RwWorldStreamer::resolveHorizontalCapsuleMove(
    const std::vector<RwMapInstance>& nearbyInstances,
    float fromX,
    float fromY,
    float footZ,
    float desiredX,
    float desiredY,
    float radius,
    float& outX,
    float& outY) const {
    const float r = std::clamp(radius, 0.18f, 0.85f);
    const float moveX = desiredX - fromX;
    const float moveY = desiredY - fromY;
    const float moveLen = std::sqrt(moveX * moveX + moveY * moveY);

    // 3 sphères empilées couvrant de +0.40m (au-dessus des marches/trottoirs) jusqu'à +1.88m (tête)
    const float sphereWorldZ[3] = {
        footZ + 0.78f,
        footZ + 1.14f,
        footZ + 1.50f
    };
    const float midX = 0.5f * (fromX + desiredX);
    const float midY = 0.5f * (fromY + desiredY);
    const float midZ = footZ + 1.14f;
    const float queryPad = r + 0.5f * moveLen + 1.25f;

    struct ColliderCandidate {
        const RwMapInstance* inst;
        std::shared_ptr<const RwMesh> mesh;
        float R[9];
    };
    std::vector<ColliderCandidate> candidates;
    candidates.reserve(8u);

    for (const auto& inst : nearbyInstances) {
        if (isNonSolidBrushModelName(inst.modelNameLower)) {
            continue;
        }
        auto mesh = findCachedMesh(inst.modelNameLower);
        if (!mesh || mesh->vertices.empty() || mesh->subMeshes.empty()) {
            continue;
        }
        float R[9];
        buildInstanceRotation3x3(inst, R);

        const float wbx = inst.posX + R[0] * mesh->boundCenter[0] + R[3] * mesh->boundCenter[1] + R[6] * mesh->boundCenter[2];
        const float wby = inst.posY + R[1] * mesh->boundCenter[0] + R[4] * mesh->boundCenter[1] + R[7] * mesh->boundCenter[2];
        const float wbz = inst.posZ + R[2] * mesh->boundCenter[0] + R[5] * mesh->boundCenter[1] + R[8] * mesh->boundCenter[2];
        const float maxR = mesh->boundRadius + queryPad;
        const float dx = wbx - midX;
        const float dy = wby - midY;
        const float dz = wbz - midZ;
        if (dx * dx + dy * dy + dz * dz > maxR * maxR) {
            continue;
        }

        ColliderCandidate cand{};
        cand.inst = &inst;
        cand.mesh = std::move(mesh);
        for (int k = 0; k < 9; ++k) cand.R[k] = R[k];
        candidates.push_back(std::move(cand));
    }

    if (candidates.empty()) {
        outX = desiredX;
        outY = desiredY;
        return false;
    }

    // Sous-découpage anti-tunneling : chaque sous-pas <= 0.14m (< r/2) empêche de traverser un mur fin
    const int substeps = std::clamp(
        static_cast<int>(std::ceil(moveLen / 0.14f)), 1, 6);
    const float subDx = moveX / static_cast<float>(substeps);
    const float subDy = moveY / static_cast<float>(substeps);

    float curX = fromX;
    float curY = fromY;
    bool collided = false;
    const float rSq = r * r;

    for (int step = 0; step < substeps; ++step) {
        const float prevStepX = curX;
        const float prevStepY = curY;
        curX += subDx;
        curY += subDy;

        // 2 passes de dépénétration par sous-pas pour résoudre proprement les angles rentrants à 90°
        for (int iter = 0; iter < 2; ++iter) {
            bool iterHit = false;

            for (const auto& cand : candidates) {
                const auto& inst = *cand.inst;
                const auto& mesh = *cand.mesh;
                const float* R = cand.R;

                // Transforme les 3 centres de sphères dans l'espace local du maillage
                float lcx[3], lcy[3], lcz[3];
                float aabbMinX = 1e9f, aabbMinY = 1e9f, aabbMinZ = 1e9f;
                float aabbMaxX = -1e9f, aabbMaxY = -1e9f, aabbMaxZ = -1e9f;
                const float aabbPad = r + 0.30f;
                for (int s = 0; s < 3; ++s) {
                    const float rx = curX - inst.posX;
                    const float ry = curY - inst.posY;
                    const float rz = sphereWorldZ[s] - inst.posZ;
                    lcx[s] = R[0] * rx + R[1] * ry + R[2] * rz;
                    lcy[s] = R[3] * rx + R[4] * ry + R[5] * rz;
                    lcz[s] = R[6] * rx + R[7] * ry + R[8] * rz;
                    aabbMinX = std::min(aabbMinX, lcx[s] - aabbPad);
                    aabbMaxX = std::max(aabbMaxX, lcx[s] + aabbPad);
                    aabbMinY = std::min(aabbMinY, lcy[s] - aabbPad);
                    aabbMaxY = std::max(aabbMaxY, lcy[s] + aabbPad);
                    aabbMinZ = std::min(aabbMinZ, lcz[s] - aabbPad);
                    aabbMaxZ = std::max(aabbMaxZ, lcz[s] + aabbPad);
                }

                const auto& verts = mesh.vertices;
                for (const auto& sm : mesh.subMeshes) {
                    if (isFoliageSubMeshTexture(sm.textureNameLower)) {
                        continue;
                    }
                    const auto& idx = sm.indices;
                    for (std::size_t i = 0; i + 2u < idx.size(); i += 3u) {
                        const RwVertex& v0 = verts[idx[i]];
                        const RwVertex& v1 = verts[idx[i + 1u]];
                        const RwVertex& v2 = verts[idx[i + 2u]];

                        // Rejet AABB ultra-rapide (>99.5% des triangles éliminés immédiatement)
                        if (std::max({v0.px, v1.px, v2.px}) < aabbMinX ||
                            std::min({v0.px, v1.px, v2.px}) > aabbMaxX ||
                            std::max({v0.py, v1.py, v2.py}) < aabbMinY ||
                            std::min({v0.py, v1.py, v2.py}) > aabbMaxY ||
                            std::max({v0.pz, v1.pz, v2.pz}) < aabbMinZ ||
                            std::min({v0.pz, v1.pz, v2.pz}) > aabbMaxZ) {
                            continue;
                        }

                        // Ignore les surfaces praticables (sols/pentes douces/plafonds horizontaux)
                        const float e1x = v1.px - v0.px, e1y = v1.py - v0.py, e1z = v1.pz - v0.pz;
                        const float e2x = v2.px - v0.px, e2y = v2.py - v0.py, e2z = v2.pz - v0.pz;
                        float lnx = e1y * e2z - e1z * e2y;
                        float lny = e1z * e2x - e1x * e2z;
                        float lnz = e1x * e2y - e1y * e2x;
                        const float nlen = std::sqrt(lnx * lnx + lny * lny + lnz * lnz);
                        if (nlen < 1e-6f) {
                            continue;
                        }
                        lnx /= nlen; lny /= nlen; lnz /= nlen;
                        const float wnz = R[2] * lnx + R[5] * lny + R[8] * lnz;
                        if (std::abs(wnz) >= 0.72f) {
                            continue;
                        }

                        for (int s = 0; s < 3; ++s) {
                            float qx = 0.0f, qy = 0.0f, qz = 0.0f;
                            closestPointOnTriangle(lcx[s], lcy[s], lcz[s], v0, v1, v2, qx, qy, qz);
                            const float ldx = lcx[s] - qx;
                            const float ldy = lcy[s] - qy;
                            const float ldz = lcz[s] - qz;
                            const float distSq = ldx * ldx + ldy * ldy + ldz * ldz;
                            if (distSq >= rSq) {
                                continue;
                            }

                            // Vecteur de repoussement en espace monde
                            const float wdx = R[0] * ldx + R[3] * ldy + R[6] * ldz;
                            const float wdy = R[1] * ldx + R[4] * ldy + R[7] * ldz;
                            const float wdz = R[2] * ldx + R[5] * ldy + R[8] * ldz;
                            const float horizSliceR = std::sqrt(std::max(0.0f, rSq - wdz * wdz));
                            const float horizDist = std::sqrt(wdx * wdx + wdy * wdy);

                            float pushDirX = 0.0f, pushDirY = 0.0f;
                            float pushMag = 0.0f;
                            if (horizDist > 1e-4f) {
                                pushDirX = wdx / horizDist;
                                pushDirY = wdy / horizDist;
                                pushMag = (horizSliceR - horizDist) + 0.002f;
                            } else {
                                // Fallback sur la normale horizontale du triangle orientée vers prevStep
                                float wnx = R[0] * lnx + R[3] * lny + R[6] * lnz;
                                float wny = R[1] * lnx + R[4] * lny + R[7] * lnz;
                                const float wnLen = std::sqrt(wnx * wnx + wny * wny);
                                if (wnLen > 1e-4f) {
                                    wnx /= wnLen; wny /= wnLen;
                                    const float backDot = wnx * (prevStepX - curX) + wny * (prevStepY - curY);
                                    if (backDot < 0.0f) { wnx = -wnx; wny = -wny; }
                                    pushDirX = wnx;
                                    pushDirY = wny;
                                    pushMag = horizSliceR + 0.002f;
                                }
                            }

                            if (pushMag > 0.0f) {
                                pushMag = std::min(pushMag, r);
                                const float pxPush = pushDirX * pushMag;
                                const float pyPush = pushDirY * pushMag;
                                curX += pxPush;
                                curY += pyPush;
                                // Met à jour les centres locaux pour le reste de la passe
                                for (int u = 0; u < 3; ++u) {
                                    const float urx = curX - inst.posX;
                                    const float ury = curY - inst.posY;
                                    const float urz = sphereWorldZ[u] - inst.posZ;
                                    lcx[u] = R[0] * urx + R[1] * ury + R[2] * urz;
                                    lcy[u] = R[3] * urx + R[4] * ury + R[5] * urz;
                                    lcz[u] = R[6] * urx + R[7] * ury + R[8] * urz;
                                }
                                collided = true;
                                iterHit = true;
                            }
                        }
                    }
                }
            }

            if (!iterHit) {
                break;
            }
        }
    }

    // Sécurité anti-éjection sur géométrie corrompue : borne le déplacement final autour du segment demandé
    const float finalDx = curX - fromX;
    const float finalDy = curY - fromY;
    const float maxAllowed = moveLen + r + 0.25f;
    if (finalDx * finalDx + finalDy * finalDy > maxAllowed * maxAllowed) {
        outX = fromX;
        outY = fromY;
        return true;
    }

    outX = curX;
    outY = curY;
    return collided;
}

bool RwWorldStreamer::isHorizontalMoveBlocked(
    const std::vector<RwMapInstance>& nearbyInstances,
    float fromX,
    float fromY,
    float footZ,
    float toX,
    float toY,
    float radius) {
    float resolvedX = toX;
    float resolvedY = toY;
    if (!resolveHorizontalCapsuleMove(
            nearbyInstances, fromX, fromY, footZ, toX, toY, radius, resolvedX, resolvedY)) {
        return false;
    }
    const float errX = resolvedX - toX;
    const float errY = resolvedY - toY;
    return (errX * errX + errY * errY) > 1e-4f;
}

bool RwWorldStreamer::raycastWorldSegment(
    const std::vector<RwMapInstance>& nearbyInstances,
    float ox, float oy, float oz,
    float tx, float ty, float tz,
    float& outHitDistance) const {
    const float sx = tx - ox;
    const float sy = ty - oy;
    const float sz = tz - oz;
    const float segLen = std::sqrt(sx * sx + sy * sy + sz * sz);
    if (segLen < 1e-4f) {
        return false;
    }
    const float dirX = sx / segLen;
    const float dirY = sy / segLen;
    const float dirZ = sz / segLen;
    const float midX = 0.5f * (ox + tx);
    const float midY = 0.5f * (oy + ty);
    const float midZ = 0.5f * (oz + tz);
    const float halfSeg = 0.5f * segLen;

    bool hitAny = false;
    float closestT = segLen;
    constexpr float kMinHitDist = 0.12f;

    for (const auto& inst : nearbyInstances) {
        if (isNonSolidBrushModelName(inst.modelNameLower)) {
            continue;
        }
        // Lecture cache pur (zéro accès disque sur le thread de rendu OpenGL)
        auto mesh = findCachedMesh(inst.modelNameLower);
        if (!mesh || mesh->vertices.empty() || mesh->subMeshes.empty()) {
            continue;
        }

        float R[9];
        buildInstanceRotation3x3(inst, R);

        // Broadphase sphère englobante en espace monde (n'ignore jamais les très grands édifices > 100m)
        const float wbx = inst.posX + R[0] * mesh->boundCenter[0] + R[3] * mesh->boundCenter[1] + R[6] * mesh->boundCenter[2];
        const float wby = inst.posY + R[1] * mesh->boundCenter[0] + R[4] * mesh->boundCenter[1] + R[7] * mesh->boundCenter[2];
        const float wbz = inst.posZ + R[2] * mesh->boundCenter[0] + R[5] * mesh->boundCenter[1] + R[8] * mesh->boundCenter[2];
        const float broadR = mesh->boundRadius + halfSeg + 1.0f;
        const float bdx = wbx - midX;
        const float bdy = wby - midY;
        const float bdz = wbz - midZ;
        if (bdx * bdx + bdy * bdy + bdz * bdz > broadR * broadR) {
            continue;
        }

        const float rx = ox - inst.posX;
        const float ry = oy - inst.posY;
        const float rz = oz - inst.posZ;
        const float lox = R[0] * rx + R[1] * ry + R[2] * rz;
        const float loy = R[3] * rx + R[4] * ry + R[5] * rz;
        const float loz = R[6] * rx + R[7] * ry + R[8] * rz;
        const float ldx = R[0] * dirX + R[1] * dirY + R[2] * dirZ;
        const float ldy = R[3] * dirX + R[4] * dirY + R[5] * dirZ;
        const float ldz = R[6] * dirX + R[7] * dirY + R[8] * dirZ;

        // Broadphase sphère englobante le long du segment
        const float cx = mesh->boundCenter[0] - lox;
        const float cy = mesh->boundCenter[1] - loy;
        const float cz = mesh->boundCenter[2] - loz;
        const float proj = cx * ldx + cy * ldy + cz * ldz;
        const float rad = mesh->boundRadius + 0.6f;
        if (proj < -rad || proj > closestT + rad) {
            continue;
        }
        const float perpX = cx - proj * ldx;
        const float perpY = cy - proj * ldy;
        const float perpZ = cz - proj * ldz;
        if (perpX * perpX + perpY * perpY + perpZ * perpZ > rad * rad) {
            continue;
        }

        const auto& verts = mesh->vertices;
        for (const auto& sm : mesh->subMeshes) {
            if (isFoliageSubMeshTexture(sm.textureNameLower)) {
                continue;
            }
            const auto& idx = sm.indices;
            for (std::size_t i = 0; i + 2u < idx.size(); i += 3u) {
                float t = 0.0f, lnx = 0.0f, lny = 0.0f, lnz = 1.0f;
                if (!rayTriangleIntersect(
                        lox, loy, loz, ldx, ldy, ldz,
                        verts[idx[i]], verts[idx[i + 1u]], verts[idx[i + 2u]],
                        t, lnx, lny, lnz)) {
                    continue;
                }
                if (t >= kMinHitDist && t < closestT) {
                    closestT = t;
                    hitAny = true;
                }
            }
        }
    }

    if (hitAny) {
        outHitDistance = closestT;
    }
    return hitAny;
}

}  // namespace mta_port::rw
