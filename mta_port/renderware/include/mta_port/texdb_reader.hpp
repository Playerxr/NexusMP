/*****************************************************************************
 *  mta_port/renderware — Lecteur open-source de textures GTA:SA :
 *    1) TexDB Mobile (*.txt + *.dxt.toc + *.dxt.dat, RLE par bloc + DXT1/3/5)
 *    2) TXD PC RenderWare 3.6 (0x0016 TexDictionary / 0x0015 TextureNative)
 *  Décode DXT1/DXT3/DXT5 en RGBA8888 en C++ pur pour compatibilité 100%
 *  OpenGL ES 3.0 (Adreno, Mali, PowerVR, émulateurs x86_64).
 *  Licence : GNU GPLv3
 *****************************************************************************/
#pragma once

#include "mta_port/rw_types.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace mta_port::rw {

// Décodeurs DXT1 / DXT3 / DXT5 -> RGBA8888 en C++ pur (zéro dépendance externe)
void decodeDxt1ToRgba(const uint8_t* src, uint32_t width, uint32_t height, bool punchThroughAlpha, std::vector<uint8_t>& outRgba);
void decodeDxt3ToRgba(const uint8_t* src, uint32_t width, uint32_t height, std::vector<uint8_t>& outRgba);
void decodeDxt5ToRgba(const uint8_t* src, uint32_t width, uint32_t height, std::vector<uint8_t>& outRgba);

// Décompresse le RLE par blocs DXT de GTA:SA Mobile TexDB (*.dxt.dat)
std::vector<uint8_t> decompressTexDbBlockRle(
    const uint8_t* src,
    std::size_t srcSize,
    uint8_t markerByte,
    std::size_t blockSizeBytes,
    std::size_t maxOutputBytes);

// Parse un fichier .txd RenderWare PC en mémoire et extrait toutes ses textures en RGBA8888
bool parsePcTxdBytes(
    const uint8_t* data,
    std::size_t size,
    std::vector<RwRgbaTexture>& outTextures);

class MobileTexDb {
public:
    MobileTexDb() = default;
    ~MobileTexDb() = default;

    MobileTexDb(const MobileTexDb&) = delete;
    MobileTexDb& operator=(const MobileTexDb&) = delete;

    // Ouvre un dossier texdb/<dbName>/ contenant <dbName>.txt, <dbName>.dxt.toc, <dbName>.dxt.dat
    bool open(const std::filesystem::path& dbDir, const std::string& dbName);
    void close();

    bool isOpen() const noexcept { return !m_entries.empty(); }
    std::size_t textureCount() const noexcept { return m_entries.size(); }

    bool hasTexture(const std::string& nameLower) const;
    bool loadTextureRgba(const std::string& nameLower, RwRgbaTexture& outTexture) const;

private:
    struct TexDbRecord {
        std::string name;
        std::string affiliateLower;
        uint32_t tocIndex{0};
        uint32_t dataOffset{0xFFFFFFFFu};
        uint32_t widthHint{0};
        uint32_t heightHint{0};
    };

    std::filesystem::path m_datPath;
    uint64_t m_datSize{0};
    std::unordered_map<std::string, TexDbRecord> m_entries;
    mutable std::mutex m_ioMutex;
};

}  // namespace mta_port::rw
