/*****************************************************************************
 *  mta_port/renderware — Implémentation de RwWorldStreamer
 *  Licence : GNU GPLv3
 *****************************************************************************/
#include "mta_port/rw_world_streamer.hpp"
#include "mta_port/rw_path_util.hpp"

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

}  // namespace mta_port::rw
