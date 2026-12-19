/*****************************************************************************
 *  mta_port/renderware — Implémentation lecteur d'archives IMG v2 (VER2)
 *  Format binaire RenderWare :
 *    - En-tête (8 octets) : magic "VER2" (4) + uint32 entryCount (4)
 *    - Répertoire (entryCount * 32 octets) :
 *        uint32 offsetSectors, uint16 streamingSizeSectors,
 *        uint16 archiveSizeSectors, char name[24] (null-terminated)
 *    - Secteur = 2048 octets
 *  Licence : GNU GPLv3
 *****************************************************************************/
#include "mta_port/img_archive.hpp"
#include "mta_port/rw_path_util.hpp"

#include <cstring>
#include <fstream>

namespace mta_port::rw {

namespace {

constexpr uint64_t kImgSectorBytes = 2048u;
constexpr uint32_t kMaxImgEntries = 200000u;

uint32_t readU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

uint16_t readU16LE(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) |
           static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8u);
}

}  // namespace

bool ImgArchive::open(const std::filesystem::path& imgPath, int archiveIndex) {
    close();

    std::error_code ec;
    if (!std::filesystem::exists(imgPath, ec) || !std::filesystem::is_regular_file(imgPath, ec)) {
        return false;
    }
    const uint64_t fsize = std::filesystem::file_size(imgPath, ec);
    if (ec || fsize < 8u) {
        return false;
    }

    std::ifstream ifs(imgPath, std::ios::binary);
    if (!ifs) {
        return false;
    }

    uint8_t header[8]{};
    ifs.read(reinterpret_cast<char*>(header), sizeof(header));
    if (!ifs || std::memcmp(header, "VER2", 4) != 0) {
        return false;
    }

    const uint32_t count = readU32LE(header + 4);
    if (count == 0 || count > kMaxImgEntries) {
        return false;
    }
    const uint64_t dirBytes = static_cast<uint64_t>(count) * 32u;
    if (8u + dirBytes > fsize) {
        return false;
    }

    std::vector<uint8_t> rawDir(static_cast<std::size_t>(dirBytes));
    ifs.read(reinterpret_cast<char*>(rawDir.data()), static_cast<std::streamsize>(rawDir.size()));
    if (!ifs) {
        return false;
    }

    m_path = imgPath;
    m_fileSize = fsize;
    m_entries.reserve(count);

    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* rec = rawDir.data() + static_cast<std::size_t>(i) * 32u;
        RwImgEntry entry{};
        entry.offsetSectors = readU32LE(rec);
        entry.streamingSizeSectors = readU16LE(rec + 4);
        entry.archiveSizeSectors = readU16LE(rec + 6);
        entry.archiveIndex = archiveIndex;

        char nameBuf[25]{};
        std::memcpy(nameBuf, rec + 8, 24);
        nameBuf[24] = '\0';
        entry.originalName = nameBuf;
        entry.nameLower = toLowerAscii(entry.originalName);

        if (!entry.nameLower.empty()) {
            m_entries[entry.nameLower] = std::move(entry);
        }
    }

    return !m_entries.empty();
}

void ImgArchive::close() {
    std::lock_guard<std::mutex> lock(m_ioMutex);
    m_path.clear();
    m_fileSize = 0;
    m_entries.clear();
}

const RwImgEntry* ImgArchive::findEntry(const std::string& nameLower) const {
    const auto it = m_entries.find(nameLower);
    return it != m_entries.end() ? &it->second : nullptr;
}

bool ImgArchive::readEntryBytes(const std::string& nameLower, std::vector<uint8_t>& outBytes) const {
    outBytes.clear();
    const RwImgEntry* entry = findEntry(nameLower);
    if (!entry) {
        return false;
    }

    const uint64_t sectors = (entry->streamingSizeSectors > 0)
        ? static_cast<uint64_t>(entry->streamingSizeSectors)
        : static_cast<uint64_t>(entry->archiveSizeSectors);
    const uint64_t byteOffset = static_cast<uint64_t>(entry->offsetSectors) * kImgSectorBytes;
    const uint64_t byteSize = sectors * kImgSectorBytes;

    if (byteSize == 0 || byteOffset >= m_fileSize || byteOffset + byteSize > m_fileSize) {
        return false;
    }
    // Garde-fou mémoire (64 Mo max pour une entrée individuelle)
    if (byteSize > 64u * 1024u * 1024u) {
        return false;
    }

    std::lock_guard<std::mutex> lock(m_ioMutex);
    std::ifstream ifs(m_path, std::ios::binary);
    if (!ifs) {
        return false;
    }
    ifs.seekg(static_cast<std::streamoff>(byteOffset), std::ios::beg);
    if (!ifs) {
        return false;
    }
    outBytes.resize(static_cast<std::size_t>(byteSize));
    ifs.read(reinterpret_cast<char*>(outBytes.data()), static_cast<std::streamsize>(byteSize));
    return static_cast<bool>(ifs);
}

std::vector<std::string> ImgArchive::listEntriesWithExtension(const std::string& extLower) const {
    std::vector<std::string> out;
    if (extLower.empty()) {
        return out;
    }
    for (const auto& [key, entry] : m_entries) {
        if (key.size() >= extLower.size() &&
            key.compare(key.size() - extLower.size(), extLower.size(), extLower) == 0) {
            out.push_back(key);
        }
    }
    return out;
}

}  // namespace mta_port::rw
