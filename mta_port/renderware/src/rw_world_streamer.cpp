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

}  // namespace

bool RwWorldStreamer::queryGroundHeight(
    const std::vector<RwMapInstance>& nearbyInstances,
    float x,
    float y,
    float refZ,
    float& outGroundZ) {
    constexpr float kRayStartOffset = 1.45f;
    constexpr float kMaxStepUp = 1.15f;
    constexpr float kMaxRayDepth = 18.0f;

    const float rayOrigZ = refZ + kRayStartOffset;
    bool found = false;
    float bestGroundZ = -1e9f;

    for (const auto& inst : nearbyInstances) {
        const float pdx = inst.posX - x;
        const float pdy = inst.posY - y;
        if (pdx * pdx + pdy * pdy > 130.0f * 130.0f) {
            continue;
        }
        auto mesh = loadModelMesh(inst.modelNameLower);
        if (!mesh || mesh->vertices.empty() || mesh->subMeshes.empty()) {
            continue;
        }

        float R[9];
        buildInstanceRotation3x3(inst, R);

        // Transforme origine (x, y, rayOrigZ) et direction (0, 0, -1) dans l'espace local du maillage
        const float rx = x - inst.posX;
        const float ry = y - inst.posY;
        const float rz = rayOrigZ - inst.posZ;
        const float lox = R[0] * rx + R[1] * ry + R[2] * rz;
        const float loy = R[3] * rx + R[4] * ry + R[5] * rz;
        const float loz = R[6] * rx + R[7] * ry + R[8] * rz;
        const float ldx = -R[2];
        const float ldy = -R[5];
        const float ldz = -R[8];

        // Broadphase sphère englobante (distance du point boundCenter au rayon)
        const float cx = mesh->boundCenter[0] - lox;
        const float cy = mesh->boundCenter[1] - loy;
        const float cz = mesh->boundCenter[2] - loz;
        const float proj = cx * ldx + cy * ldy + cz * ldz;
        const float perpX = cx - proj * ldx;
        const float perpY = cy - proj * ldy;
        const float perpZ = cz - proj * ldz;
        const float rad = mesh->boundRadius + 1.0f;
        if (perpX * perpX + perpY * perpY + perpZ * perpZ > rad * rad) {
            continue;
        }

        const auto& verts = mesh->vertices;
        for (const auto& sm : mesh->subMeshes) {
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
                // Normale monde Z : surface praticable (sol, trottoir, escalier, pente douce)
                const float wnz = R[2] * lnx + R[5] * lny + R[8] * lnz;
                if (std::abs(wnz) < 0.45f) {
                    continue;
                }
                const float hitZ = rayOrigZ - t;
                if (hitZ <= refZ + kMaxStepUp && hitZ > bestGroundZ) {
                    bestGroundZ = hitZ;
                    found = true;
                }
            }
        }
    }

    if (found) {
        outGroundZ = bestGroundZ;
    }
    return found;
}

bool RwWorldStreamer::isHorizontalMoveBlocked(
    const std::vector<RwMapInstance>& nearbyInstances,
    float fromX,
    float fromY,
    float footZ,
    float toX,
    float toY,
    float radius) {
    const float mx = toX - fromX;
    const float my = toY - fromY;
    const float mlen = std::sqrt(mx * mx + my * my);
    if (mlen < 1e-4f) {
        return false;
    }
    const float dirX = mx / mlen;
    const float dirY = my / mlen;
    const float maxDist = mlen + radius;
    const float rayZ = footZ + 0.92f;

    for (const auto& inst : nearbyInstances) {
        const float pdx = inst.posX - fromX;
        const float pdy = inst.posY - fromY;
        if (pdx * pdx + pdy * pdy > 90.0f * 90.0f) {
            continue;
        }
        auto mesh = loadModelMesh(inst.modelNameLower);
        if (!mesh || mesh->vertices.empty() || mesh->subMeshes.empty()) {
            continue;
        }

        float R[9];
        buildInstanceRotation3x3(inst, R);

        const float rx = fromX - inst.posX;
        const float ry = fromY - inst.posY;
        const float rz = rayZ - inst.posZ;
        const float lox = R[0] * rx + R[1] * ry + R[2] * rz;
        const float loy = R[3] * rx + R[4] * ry + R[5] * rz;
        const float loz = R[6] * rx + R[7] * ry + R[8] * rz;
        const float ldx = R[0] * dirX + R[1] * dirY;
        const float ldy = R[3] * dirX + R[4] * dirY;
        const float ldz = R[6] * dirX + R[7] * dirY;

        const float cx = mesh->boundCenter[0] - lox;
        const float cy = mesh->boundCenter[1] - loy;
        const float cz = mesh->boundCenter[2] - loz;
        const float proj = cx * ldx + cy * ldy + cz * ldz;
        if (proj < -(mesh->boundRadius + 1.0f) || proj > maxDist + mesh->boundRadius + 1.0f) {
            continue;
        }
        const float perpX = cx - proj * ldx;
        const float perpY = cy - proj * ldy;
        const float perpZ = cz - proj * ldz;
        const float rad = mesh->boundRadius + 1.0f;
        if (perpX * perpX + perpY * perpY + perpZ * perpZ > rad * rad) {
            continue;
        }

        const auto& verts = mesh->vertices;
        for (const auto& sm : mesh->subMeshes) {
            const auto& idx = sm.indices;
            for (std::size_t i = 0; i + 2u < idx.size(); i += 3u) {
                float t = 0.0f, lnx = 0.0f, lny = 0.0f, lnz = 1.0f;
                if (!rayTriangleIntersect(
                        lox, loy, loz, ldx, ldy, ldz,
                        verts[idx[i]], verts[idx[i + 1u]], verts[idx[i + 2u]],
                        t, lnx, lny, lnz)) {
                    continue;
                }
                if (t <= maxDist) {
                    const float wnz = R[2] * lnx + R[5] * lny + R[8] * lnz;
                    if (std::abs(wnz) < 0.45f) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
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

    bool hitAny = false;
    float closestT = segLen;
    constexpr float kMinHitDist = 0.12f;

    for (const auto& inst : nearbyInstances) {
        const float pdx = inst.posX - midX;
        const float pdy = inst.posY - midY;
        if (pdx * pdx + pdy * pdy > 95.0f * 95.0f) {
            continue;
        }
        // Lecture cache pur (zéro accès disque sur le thread de rendu OpenGL)
        auto mesh = findCachedMesh(inst.modelNameLower);
        if (!mesh || mesh->vertices.empty() || mesh->subMeshes.empty()) {
            continue;
        }

        float R[9];
        buildInstanceRotation3x3(inst, R);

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
