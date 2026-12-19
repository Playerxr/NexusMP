/*****************************************************************************
 *  mta_port/renderware — Implémentation chargeur .DAT / .IDE / .IPL (texte & bnry)
 *  Licence : GNU GPLv3
 *****************************************************************************/
#include "mta_port/ide_ipl_loader.hpp"
#include "mta_port/rw_path_util.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace mta_port::rw {

namespace {

std::vector<std::string> splitCommaFields(const std::string& line) {
    std::vector<std::string> fields;
    std::string cur;
    for (char c : line) {
        if (c == '#') {
            break;
        }
        if (c == ',' || c == '\t') {
            std::string trimmed = trimWhitespace(cur);
            if (!trimmed.empty()) {
                fields.push_back(std::move(trimmed));
            }
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    std::string tail = trimWhitespace(cur);
    if (!tail.empty()) {
        fields.push_back(std::move(tail));
    }
    return fields;
}

bool readFileText(const std::filesystem::path& path, std::string& out) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        return false;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    out = ss.str();
    return true;
}

uint32_t readU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

int32_t readI32LE(const uint8_t* p) {
    return static_cast<int32_t>(readU32LE(p));
}

float readF32LE(const uint8_t* p) {
    const uint32_t bits = readU32LE(p);
    float val = 0.0f;
    std::memcpy(&val, &bits, sizeof(val));
    return val;
}

bool isLikelyLodName(const std::string& lowerName) {
    if (lowerName.size() >= 3 &&
        lowerName[0] == 'l' && lowerName[1] == 'o' && lowerName[2] == 'd') {
        return true;
    }
    if (lowerName.find("_lod") != std::string::npos) {
        return true;
    }
    return false;
}

}  // namespace

void IdeIplWorld::clear() {
    m_modelsById.clear();
    m_idByModelNameLower.clear();
    m_instances.clear();
    m_ideFilesLoaded = 0;
    m_textIplFilesLoaded = 0;
    m_binaryIplFilesLoaded = 0;
}

bool IdeIplWorld::parseDatFile(const std::filesystem::path& datPath, DatManifest& outManifest) {
    std::string content;
    if (!readFileText(datPath, content)) {
        return false;
    }

    std::istringstream iss(content);
    std::string line;
    while (std::getline(iss, line)) {
        const auto hashPos = line.find('#');
        if (hashPos != std::string::npos) {
            line.erase(hashPos);
        }
        line = trimWhitespace(line);
        if (line.empty()) {
            continue;
        }
        std::istringstream ls(line);
        std::string directive;
        std::string relPath;
        if (!(ls >> directive >> relPath)) {
            continue;
        }
        const std::string dirLower = toLowerAscii(directive);
        if (dirLower == "ide") {
            outManifest.idePaths.push_back(relPath);
        } else if (dirLower == "ipl") {
            outManifest.iplPaths.push_back(relPath);
        } else if (dirLower == "img") {
            outManifest.imgPaths.push_back(relPath);
        }
    }
    return true;
}

bool IdeIplWorld::parseIdeFile(const std::filesystem::path& idePath) {
    std::string content;
    if (!readFileText(idePath, content)) {
        return false;
    }
    if (parseIdeText(content)) {
        m_ideFilesLoaded += 1;
        return true;
    }
    return false;
}

bool IdeIplWorld::parseIdeText(const std::string& content) {
    enum class Section { NONE, OBJS, TOBJ, CARS, PEDS };
    Section section = Section::NONE;

    std::istringstream iss(content);
    std::string line;
    bool parsedAny = false;

    while (std::getline(iss, line)) {
        const auto hashPos = line.find('#');
        if (hashPos != std::string::npos) {
            line.erase(hashPos);
        }
        const std::string trimmed = trimWhitespace(line);
        if (trimmed.empty()) {
            continue;
        }

        const std::string low = toLowerAscii(trimmed);
        if (low == "objs") { section = Section::OBJS; continue; }
        if (low == "tobj") { section = Section::TOBJ; continue; }
        if (low == "cars") { section = Section::CARS; continue; }
        if (low == "peds") { section = Section::PEDS; continue; }
        if (low == "end")  { section = Section::NONE; continue; }
        if (section == Section::NONE) {
            continue;
        }

        const auto fields = splitCommaFields(trimmed);
        if (fields.size() < 3) {
            continue;
        }

        char* endPtr = nullptr;
        const long idVal = std::strtol(fields[0].c_str(), &endPtr, 10);
        if (endPtr == fields[0].c_str() || idVal < 0 || idVal > 100000) {
            continue;
        }

        RwModelDef def{};
        def.id = static_cast<int32_t>(idVal);
        def.modelName = fields[1];
        def.modelNameLower = toLowerAscii(fields[1]);
        def.txdName = fields[2];
        def.txdNameLower = toLowerAscii(fields[2]);

        if (section == Section::OBJS) {
            def.kind = RwModelKind::OBJECT;
            // GTA:SA objs: id, model, txd, drawDist, flags  OU  id, model, txd, meshCount, drawDist, flags
            if (fields.size() >= 6) {
                def.drawDistance = std::strtof(fields[4].c_str(), nullptr);
                def.flags = static_cast<uint32_t>(std::strtoul(fields[5].c_str(), nullptr, 10));
            } else if (fields.size() >= 5) {
                def.drawDistance = std::strtof(fields[3].c_str(), nullptr);
                def.flags = static_cast<uint32_t>(std::strtoul(fields[4].c_str(), nullptr, 10));
            } else if (fields.size() >= 4) {
                def.drawDistance = std::strtof(fields[3].c_str(), nullptr);
            }
        } else if (section == Section::TOBJ) {
            def.kind = RwModelKind::TIMED_OBJECT;
            // GTA:SA tobj: id, model, txd, drawDist, flags, timeOn, timeOff
            //          OU  id, model, txd, meshCount, drawDist, flags, timeOn, timeOff
            if (fields.size() >= 8) {
                def.drawDistance = std::strtof(fields[4].c_str(), nullptr);
                def.flags = static_cast<uint32_t>(std::strtoul(fields[5].c_str(), nullptr, 10));
                def.timeOn = static_cast<int8_t>(std::strtol(fields[6].c_str(), nullptr, 10));
                def.timeOff = static_cast<int8_t>(std::strtol(fields[7].c_str(), nullptr, 10));
            } else if (fields.size() >= 7) {
                def.drawDistance = std::strtof(fields[3].c_str(), nullptr);
                def.flags = static_cast<uint32_t>(std::strtoul(fields[4].c_str(), nullptr, 10));
                def.timeOn = static_cast<int8_t>(std::strtol(fields[5].c_str(), nullptr, 10));
                def.timeOff = static_cast<int8_t>(std::strtol(fields[6].c_str(), nullptr, 10));
            } else if (fields.size() >= 5) {
                def.drawDistance = std::strtof(fields[3].c_str(), nullptr);
                def.flags = static_cast<uint32_t>(std::strtoul(fields[4].c_str(), nullptr, 10));
            }
        } else if (section == Section::CARS) {
            def.kind = RwModelKind::VEHICLE;
            def.drawDistance = 120.0f;
        } else if (section == Section::PEDS) {
            def.kind = RwModelKind::PED;
            def.drawDistance = 80.0f;
        }

        m_idByModelNameLower[def.modelNameLower] = def.id;
        m_modelsById[def.id] = std::move(def);
        parsedAny = true;
    }
    return parsedAny;
}

bool IdeIplWorld::parseTextIplFile(const std::filesystem::path& iplPath) {
    std::string content;
    if (!readFileText(iplPath, content)) {
        return false;
    }
    parseTextIplString(content);
    m_textIplFilesLoaded += 1;
    return true;
}

bool IdeIplWorld::parseTextIplString(const std::string& content) {
    bool inInst = false;
    std::istringstream iss(content);
    std::string line;
    bool addedAny = false;

    while (std::getline(iss, line)) {
        const auto hashPos = line.find('#');
        if (hashPos != std::string::npos) {
            line.erase(hashPos);
        }
        const std::string trimmed = trimWhitespace(line);
        if (trimmed.empty()) {
            continue;
        }
        const std::string low = toLowerAscii(trimmed);
        if (low == "inst") { inInst = true; continue; }
        if (low == "end")  { inInst = false; continue; }
        if (!inInst) {
            continue;
        }

        const auto f = splitCommaFields(trimmed);
        if (f.size() < 10) {
            continue;
        }

        RwMapInstance inst{};
        inst.modelId = static_cast<int32_t>(std::strtol(f[0].c_str(), nullptr, 10));
        inst.modelNameLower = toLowerAscii(f[1]);
        inst.interior = static_cast<int32_t>(std::strtol(f[2].c_str(), nullptr, 10));
        inst.posX = std::strtof(f[3].c_str(), nullptr);
        inst.posY = std::strtof(f[4].c_str(), nullptr);
        inst.posZ = std::strtof(f[5].c_str(), nullptr);
        inst.rotX = std::strtof(f[6].c_str(), nullptr);
        inst.rotY = std::strtof(f[7].c_str(), nullptr);
        inst.rotZ = std::strtof(f[8].c_str(), nullptr);
        inst.rotW = std::strtof(f[9].c_str(), nullptr);
        inst.lodIndex = (f.size() >= 11)
            ? static_cast<int32_t>(std::strtol(f[10].c_str(), nullptr, 10))
            : -1;
        inst.fromBinaryIpl = false;

        m_instances.push_back(std::move(inst));
        addedAny = true;
    }
    return addedAny;
}

bool IdeIplWorld::parseBinaryIplBytes(const uint8_t* data, std::size_t size) {
    if (!data || size < 76u || std::memcmp(data, "bnry", 4) != 0) {
        return false;
    }

    const uint32_t numInstances = readU32LE(data + 4);
    const uint32_t instOffset = readU32LE(data + 28);
    if (numInstances == 0) {
        m_binaryIplFilesLoaded += 1;
        return true;
    }
    if (instOffset < 76u || instOffset >= size) {
        return false;
    }
    const uint64_t requiredBytes = static_cast<uint64_t>(instOffset) + static_cast<uint64_t>(numInstances) * 40u;
    if (requiredBytes > size) {
        return false;
    }

    m_instances.reserve(m_instances.size() + numInstances);
    for (uint32_t i = 0; i < numInstances; ++i) {
        const uint8_t* rec = data + instOffset + static_cast<std::size_t>(i) * 40u;
        RwMapInstance inst{};
        inst.posX = readF32LE(rec + 0);
        inst.posY = readF32LE(rec + 4);
        inst.posZ = readF32LE(rec + 8);
        inst.rotX = readF32LE(rec + 12);
        inst.rotY = readF32LE(rec + 16);
        inst.rotZ = readF32LE(rec + 20);
        inst.rotW = readF32LE(rec + 24);
        inst.modelId = readI32LE(rec + 28);
        inst.interior = readI32LE(rec + 32);
        inst.lodIndex = readI32LE(rec + 36);
        inst.fromBinaryIpl = true;

        if (const RwModelDef* def = findModelDef(inst.modelId)) {
            inst.modelNameLower = def->modelNameLower;
        }
        m_instances.push_back(std::move(inst));
    }

    m_binaryIplFilesLoaded += 1;
    return true;
}

const RwModelDef* IdeIplWorld::findModelDef(int32_t id) const {
    const auto it = m_modelsById.find(id);
    return it != m_modelsById.end() ? &it->second : nullptr;
}

const RwModelDef* IdeIplWorld::findModelDefByName(const std::string& modelNameLower) const {
    const auto it = m_idByModelNameLower.find(modelNameLower);
    if (it == m_idByModelNameLower.end()) {
        return nullptr;
    }
    return findModelDef(it->second);
}

std::vector<const RwMapInstance*> IdeIplWorld::queryInstancesNear(
    float x,
    float y,
    float z,
    float radius,
    std::size_t maxResults,
    int32_t interiorFilter,
    bool skipLodProxies,
    int gameHour) const {
    const float r2 = radius * radius;
    struct Candidate {
        const RwMapInstance* inst;
        float sortScore;
    };
    std::vector<Candidate> candidates;
    candidates.reserve(std::min<std::size_t>(maxResults * 2u, 1024u));

    for (const auto& inst : m_instances) {
        if ((inst.interior & 0xFF) != interiorFilter) {
            continue;
        }
        if (inst.modelNameLower.empty()) {
            continue;
        }
        if (skipLodProxies && isLikelyLodName(inst.modelNameLower)) {
            continue;
        }
        const float dx = inst.posX - x;
        const float dy = inst.posY - y;
        const float dz = inst.posZ - z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > r2) {
            continue;
        }

        float drawDist = 120.0f;
        if (const RwModelDef* def = findModelDef(inst.modelId)) {
            // Filtre les objets temporels TOBJ hors plage horaire (évite le Z-fighting jour/nuit)
            if (!def->isActiveAtHour(gameHour)) {
                continue;
            }
            if (def->drawDistance > 1.0f) {
                drawDist = def->drawDistance;
                // Ne gaspille pas le budget sur de petits props (dd=40m) situés à 150m
                const float maxDraw = std::min(radius, std::max(drawDist + 30.0f, 75.0f));
                if (d2 > maxDraw * maxDraw) {
                    continue;
                }
            }
        }

        // Priorise les grandes tuiles structurelles (routes, sols, bâtiments dd >= 110m)
        // devant les petits props (poubelles, clôtures, bancs) afin de ne jamais trouer le sol
        const float weight = (drawDist >= 115.0f) ? 0.38f : ((drawDist >= 85.0f) ? 0.72f : 1.0f);
        candidates.push_back(Candidate{&inst, d2 * weight});
    }

    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
        return a.sortScore < b.sortScore;
    });

    if (candidates.size() > maxResults) {
        candidates.resize(maxResults);
    }

    std::vector<const RwMapInstance*> result;
    result.reserve(candidates.size());
    for (const auto& c : candidates) {
        result.push_back(c.inst);
    }
    return result;
}

}  // namespace mta_port::rw
