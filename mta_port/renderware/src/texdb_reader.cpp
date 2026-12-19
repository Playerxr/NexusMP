/*****************************************************************************
 *  mta_port/renderware — Implémentation TexDB Mobile (RLE+DXT1/3/5) & TXD PC
 *  Licence : GNU GPLv3
 *****************************************************************************/
#include "mta_port/texdb_reader.hpp"
#include "mta_port/rw_path_util.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <sstream>

namespace mta_port::rw {

namespace {

constexpr uint32_t kGlUnsignedByteRgba   = 0x1401u;
constexpr uint32_t kGlUnsignedShort565   = 0x8363u;
constexpr uint32_t kGlCompressedRgbDxt1  = 0x83F0u;
constexpr uint32_t kGlCompressedRgbaDxt1 = 0x83F1u;
constexpr uint32_t kGlCompressedRgbaDxt3 = 0x83F2u;
constexpr uint32_t kGlCompressedRgbaDxt5 = 0x83F3u;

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

void unpackRgb565(uint16_t c, uint8_t& r, uint8_t& g, uint8_t& b) {
    const uint32_t r5 = (c >> 11u) & 0x1Fu;
    const uint32_t g6 = (c >> 5u) & 0x3Fu;
    const uint32_t b5 = c & 0x1Fu;
    r = static_cast<uint8_t>((r5 << 3u) | (r5 >> 2u));
    g = static_cast<uint8_t>((g6 << 2u) | (g6 >> 4u));
    b = static_cast<uint8_t>((b5 << 3u) | (b5 >> 2u));
}

void decodeColorBlock4x4(
    const uint8_t* blk,
    bool allowTransparentMode,
    uint8_t outColors[16][4]) {
    const uint16_t c0 = readU16LE(blk + 0u);
    const uint16_t c1 = readU16LE(blk + 2u);
    const uint32_t lut = readU32LE(blk + 4u);

    uint8_t pal[4][4]{};
    unpackRgb565(c0, pal[0][0], pal[0][1], pal[0][2]); pal[0][3] = 255u;
    unpackRgb565(c1, pal[1][0], pal[1][1], pal[1][2]); pal[1][3] = 255u;

    if (c0 > c1 || !allowTransparentMode) {
        for (int ch = 0; ch < 3; ++ch) {
            pal[2][ch] = static_cast<uint8_t>((2u * pal[0][ch] + pal[1][ch] + 1u) / 3u);
            pal[3][ch] = static_cast<uint8_t>((pal[0][ch] + 2u * pal[1][ch] + 1u) / 3u);
        }
        pal[2][3] = 255u;
        pal[3][3] = 255u;
    } else {
        for (int ch = 0; ch < 3; ++ch) {
            pal[2][ch] = static_cast<uint8_t>((pal[0][ch] + pal[1][ch]) / 2u);
            pal[3][ch] = 0u;
        }
        pal[2][3] = 255u;
        pal[3][3] = 0u;
    }

    for (int i = 0; i < 16; ++i) {
        const uint32_t code = (lut >> (i * 2)) & 3u;
        outColors[i][0] = pal[code][0];
        outColors[i][1] = pal[code][1];
        outColors[i][2] = pal[code][2];
        outColors[i][3] = pal[code][3];
    }
}

std::size_t computeMipChainBytes(uint32_t w, uint32_t h, bool hasMips, std::size_t blockBytes) {
    std::size_t total = 0;
    uint32_t cw = std::max<uint32_t>(1u, w);
    uint32_t ch = std::max<uint32_t>(1u, h);
    while (true) {
        const std::size_t bw = std::max<std::size_t>(1u, (cw + 3u) / 4u);
        const std::size_t bh = std::max<std::size_t>(1u, (ch + 3u) / 4u);
        total += bw * bh * blockBytes;
        if (!hasMips || (cw == 1u && ch == 1u)) {
            break;
        }
        cw = std::max<uint32_t>(1u, cw / 2u);
        ch = std::max<uint32_t>(1u, ch / 2u);
    }
    return total;
}

std::size_t computeUncompressedMipChainBytes(uint32_t w, uint32_t h, bool hasMips, std::size_t bytesPerPixel) {
    std::size_t total = 0;
    uint32_t cw = std::max<uint32_t>(1u, w);
    uint32_t ch = std::max<uint32_t>(1u, h);
    while (true) {
        total += static_cast<std::size_t>(cw) * ch * bytesPerPixel;
        if (!hasMips || (cw == 1u && ch == 1u)) {
            break;
        }
        cw = std::max<uint32_t>(1u, cw / 2u);
        ch = std::max<uint32_t>(1u, ch / 2u);
    }
    return total;
}

void decodeRgb565ToRgba(const uint8_t* src, uint32_t width, uint32_t height, std::vector<uint8_t>& outRgba) {
    const std::size_t pixelCount = static_cast<std::size_t>(width) * height;
    outRgba.resize(pixelCount * 4u);
    for (std::size_t i = 0; i < pixelCount; ++i) {
        uint8_t r = 0, g = 0, b = 0;
        unpackRgb565(readU16LE(src + i * 2u), r, g, b);
        outRgba[i * 4u + 0u] = r;
        outRgba[i * 4u + 1u] = g;
        outRgba[i * 4u + 2u] = b;
        outRgba[i * 4u + 3u] = 255u;
    }
}

}  // namespace

void decodeDxt1ToRgba(
    const uint8_t* src,
    uint32_t width,
    uint32_t height,
    bool punchThroughAlpha,
    std::vector<uint8_t>& outRgba) {
    outRgba.assign(static_cast<std::size_t>(width) * height * 4u, 255u);
    const uint32_t blocksX = std::max<uint32_t>(1u, (width + 3u) / 4u);
    const uint32_t blocksY = std::max<uint32_t>(1u, (height + 3u) / 4u);

    for (uint32_t by = 0; by < blocksY; ++by) {
        for (uint32_t bx = 0; bx < blocksX; ++bx) {
            const uint8_t* blk = src + (static_cast<std::size_t>(by) * blocksX + bx) * 8u;
            uint8_t px[16][4];
            decodeColorBlock4x4(blk, punchThroughAlpha, px);
            for (uint32_t py = 0; py < 4u; ++py) {
                const uint32_t y = by * 4u + py;
                if (y >= height) continue;
                for (uint32_t pxIdx = 0; pxIdx < 4u; ++pxIdx) {
                    const uint32_t x = bx * 4u + pxIdx;
                    if (x >= width) continue;
                    const std::size_t dstOff = (static_cast<std::size_t>(y) * width + x) * 4u;
                    const auto& c = px[py * 4u + pxIdx];
                    outRgba[dstOff + 0u] = c[0];
                    outRgba[dstOff + 1u] = c[1];
                    outRgba[dstOff + 2u] = c[2];
                    outRgba[dstOff + 3u] = punchThroughAlpha ? c[3] : 255u;
                }
            }
        }
    }
}

void decodeDxt3ToRgba(
    const uint8_t* src,
    uint32_t width,
    uint32_t height,
    std::vector<uint8_t>& outRgba) {
    outRgba.assign(static_cast<std::size_t>(width) * height * 4u, 255u);
    const uint32_t blocksX = std::max<uint32_t>(1u, (width + 3u) / 4u);
    const uint32_t blocksY = std::max<uint32_t>(1u, (height + 3u) / 4u);

    for (uint32_t by = 0; by < blocksY; ++by) {
        for (uint32_t bx = 0; bx < blocksX; ++bx) {
            const uint8_t* blk = src + (static_cast<std::size_t>(by) * blocksX + bx) * 16u;
            uint8_t px[16][4];
            decodeColorBlock4x4(blk + 8u, false, px);
            for (uint32_t i = 0; i < 16u; ++i) {
                const uint8_t alphaByte = blk[i / 2u];
                const uint8_t a4 = (i & 1u) ? (alphaByte >> 4u) : (alphaByte & 0x0Fu);
                px[i][3] = static_cast<uint8_t>((a4 << 4u) | a4);
            }
            for (uint32_t py = 0; py < 4u; ++py) {
                const uint32_t y = by * 4u + py;
                if (y >= height) continue;
                for (uint32_t pxIdx = 0; pxIdx < 4u; ++pxIdx) {
                    const uint32_t x = bx * 4u + pxIdx;
                    if (x >= width) continue;
                    const std::size_t dstOff = (static_cast<std::size_t>(y) * width + x) * 4u;
                    const auto& c = px[py * 4u + pxIdx];
                    outRgba[dstOff + 0u] = c[0];
                    outRgba[dstOff + 1u] = c[1];
                    outRgba[dstOff + 2u] = c[2];
                    outRgba[dstOff + 3u] = c[3];
                }
            }
        }
    }
}

void decodeDxt5ToRgba(
    const uint8_t* src,
    uint32_t width,
    uint32_t height,
    std::vector<uint8_t>& outRgba) {
    outRgba.assign(static_cast<std::size_t>(width) * height * 4u, 255u);
    const uint32_t blocksX = std::max<uint32_t>(1u, (width + 3u) / 4u);
    const uint32_t blocksY = std::max<uint32_t>(1u, (height + 3u) / 4u);

    for (uint32_t by = 0; by < blocksY; ++by) {
        for (uint32_t bx = 0; bx < blocksX; ++bx) {
            const uint8_t* blk = src + (static_cast<std::size_t>(by) * blocksX + bx) * 16u;
            uint8_t aPal[8]{};
            aPal[0] = blk[0];
            aPal[1] = blk[1];
            if (aPal[0] > aPal[1]) {
                for (int k = 1; k <= 6; ++k) {
                    aPal[k + 1] = static_cast<uint8_t>(((7 - k) * aPal[0] + k * aPal[1] + 3) / 7);
                }
            } else {
                for (int k = 1; k <= 4; ++k) {
                    aPal[k + 1] = static_cast<uint8_t>(((5 - k) * aPal[0] + k * aPal[1] + 2) / 5);
                }
                aPal[6] = 0u;
                aPal[7] = 255u;
            }

            uint64_t aBits = 0;
            for (int k = 0; k < 6; ++k) {
                aBits |= static_cast<uint64_t>(blk[2 + k]) << (k * 8);
            }

            uint8_t px[16][4];
            decodeColorBlock4x4(blk + 8u, false, px);
            for (uint32_t i = 0; i < 16u; ++i) {
                const uint32_t code = static_cast<uint32_t>((aBits >> (i * 3u)) & 7u);
                px[i][3] = aPal[code];
            }

            for (uint32_t py = 0; py < 4u; ++py) {
                const uint32_t y = by * 4u + py;
                if (y >= height) continue;
                for (uint32_t pxIdx = 0; pxIdx < 4u; ++pxIdx) {
                    const uint32_t x = bx * 4u + pxIdx;
                    if (x >= width) continue;
                    const std::size_t dstOff = (static_cast<std::size_t>(y) * width + x) * 4u;
                    const auto& c = px[py * 4u + pxIdx];
                    outRgba[dstOff + 0u] = c[0];
                    outRgba[dstOff + 1u] = c[1];
                    outRgba[dstOff + 2u] = c[2];
                    outRgba[dstOff + 3u] = c[3];
                }
            }
        }
    }
}

std::vector<uint8_t> decompressTexDbBlockRle(
    const uint8_t* src,
    std::size_t srcSize,
    uint8_t markerByte,
    std::size_t blockSizeBytes,
    std::size_t maxOutputBytes) {
    std::vector<uint8_t> out;
    if (!src || srcSize == 0 || blockSizeBytes == 0) {
        return out;
    }
    out.reserve(std::min<std::size_t>(maxOutputBytes, 256u * 1024u));

    std::size_t i = 0;
    while (i < srcSize && out.size() < maxOutputBytes) {
        if (src[i] == markerByte) {
            if (i + 2u + blockSizeBytes > srcSize) {
                break;
            }
            const uint8_t repeatCount = src[i + 1u];
            const uint8_t* blockPtr = src + i + 2u;
            for (uint8_t r = 0; r < repeatCount && out.size() + blockSizeBytes <= maxOutputBytes; ++r) {
                out.insert(out.end(), blockPtr, blockPtr + blockSizeBytes);
            }
            i += 2u + blockSizeBytes;
        } else {
            if (i + blockSizeBytes > srcSize) {
                const std::size_t rem = std::min(srcSize - i, maxOutputBytes - out.size());
                out.insert(out.end(), src + i, src + i + rem);
                break;
            }
            const std::size_t toCopy = std::min(blockSizeBytes, maxOutputBytes - out.size());
            out.insert(out.end(), src + i, src + i + toCopy);
            i += blockSizeBytes;
        }
    }
    return out;
}

bool parsePcTxdBytes(
    const uint8_t* data,
    std::size_t size,
    std::vector<RwRgbaTexture>& outTextures) {
    outTextures.clear();
    if (!data || size < 12u) {
        return false;
    }
    const uint32_t rootType = readU32LE(data + 0u);
    const uint32_t rootSize = readU32LE(data + 4u);
    if (rootType != 0x0016u || 12u + rootSize > size) {
        return false;
    }

    std::size_t pos = 12u;
    const std::size_t rootEnd = 12u + rootSize;
    while (pos + 12u <= rootEnd) {
        const uint32_t ct = readU32LE(data + pos + 0u);
        const uint32_t cs = readU32LE(data + pos + 4u);
        if (pos + 12u + cs > rootEnd) break;

        if (ct == 0x0015u && cs >= 12u) {
            // TextureNative -> premier sous-chunk = Struct (0x0001)
            const std::size_t sPos = pos + 12u;
            const uint32_t st = readU32LE(data + sPos + 0u);
            const uint32_t ss = readU32LE(data + sPos + 4u);
            if (st == 0x0001u && ss >= 92u && sPos + 12u + ss <= pos + 12u + cs) {
                const uint8_t* b = data + sPos + 12u;
                // D3D9/D3D8 TextureNative struct:
                // [0..3] platformId (8=D3D8, 9=D3D9)
                // [4..7] filterFlags
                // [8..39] name[32]
                // [40..71] maskName[32]
                // [72..75] rasterFormat
                // [76..79] d3dFormat (FourCC: 'DXT1','DXT3','DXT5' ou alpha flag)
                // [80..81] width, [82..83] height
                // [84] depth, [85] numLevels, [86] rasterType, [87] compression/flags
                // [88..91] mip0Size
                char nameBuf[33]{};
                std::memcpy(nameBuf, b + 8u, 32u);
                const uint16_t width = readU16LE(b + 80u);
                const uint16_t height = readU16LE(b + 82u);
                const uint8_t depth = b[84u];
                const uint32_t mip0Size = readU32LE(b + 88u);

                if (width > 0 && height > 0 && width <= 4096 && height <= 4096 &&
                    92u + mip0Size <= ss) {
                    const uint8_t* pixels = b + 92u;
                    RwRgbaTexture tex{};
                    tex.name = nameBuf;
                    tex.width = width;
                    tex.height = height;

                    const bool isDxt1 = (std::memcmp(b + 76u, "DXT1", 4) == 0);
                    const bool isDxt3 = (std::memcmp(b + 76u, "DXT3", 4) == 0);
                    const bool isDxt5 = (std::memcmp(b + 76u, "DXT5", 4) == 0);

                    const std::size_t blocks =
                        std::max<std::size_t>(1u, (width + 3u) / 4u) *
                        std::max<std::size_t>(1u, (height + 3u) / 4u);

                    if (isDxt1 && mip0Size >= blocks * 8u) {
                        decodeDxt1ToRgba(pixels, width, height, false, tex.rgba);
                        outTextures.push_back(std::move(tex));
                    } else if (isDxt3 && mip0Size >= blocks * 16u) {
                        tex.hasAlpha = true;
                        decodeDxt3ToRgba(pixels, width, height, tex.rgba);
                        outTextures.push_back(std::move(tex));
                    } else if (isDxt5 && mip0Size >= blocks * 16u) {
                        tex.hasAlpha = true;
                        decodeDxt5ToRgba(pixels, width, height, tex.rgba);
                        outTextures.push_back(std::move(tex));
                    } else if (depth == 32u && mip0Size >= static_cast<std::size_t>(width) * height * 4u) {
                        tex.hasAlpha = true;
                        tex.rgba.resize(static_cast<std::size_t>(width) * height * 4u);
                        for (std::size_t p = 0; p < static_cast<std::size_t>(width) * height; ++p) {
                            // BGRA -> RGBA
                            tex.rgba[p * 4u + 0u] = pixels[p * 4u + 2u];
                            tex.rgba[p * 4u + 1u] = pixels[p * 4u + 1u];
                            tex.rgba[p * 4u + 2u] = pixels[p * 4u + 0u];
                            tex.rgba[p * 4u + 3u] = pixels[p * 4u + 3u];
                        }
                        outTextures.push_back(std::move(tex));
                    }
                }
            }
        }
        pos += 12u + cs;
    }
    return !outTextures.empty();
}

bool MobileTexDb::open(const std::filesystem::path& dbDir, const std::string& dbName) {
    close();

    const std::filesystem::path txtPath = resolveCaseInsensitivePath(dbDir, dbName + ".txt");
    const std::filesystem::path tocPath = resolveCaseInsensitivePath(dbDir, dbName + ".dxt.toc");
    const std::filesystem::path datPath = resolveCaseInsensitivePath(dbDir, dbName + ".dxt.dat");
    if (txtPath.empty() || tocPath.empty() || datPath.empty()) {
        return false;
    }

    std::error_code ec;
    const uint64_t datSize = std::filesystem::file_size(datPath, ec);
    if (ec || datSize < 16u) {
        return false;
    }

    // Lit la table d'offsets .dxt.toc (uint32 par ligne du .txt)
    std::ifstream tocFs(tocPath, std::ios::binary);
    if (!tocFs) {
        return false;
    }
    tocFs.seekg(0, std::ios::end);
    const std::streamoff tocLen = tocFs.tellg();
    tocFs.seekg(0, std::ios::beg);
    if (tocLen < 4 || (tocLen % 4) != 0) {
        return false;
    }
    std::vector<uint8_t> tocRaw(static_cast<std::size_t>(tocLen));
    tocFs.read(reinterpret_cast<char*>(tocRaw.data()), tocLen);
    if (!tocFs) {
        return false;
    }
    const std::size_t tocCount = tocRaw.size() / 4u;
    std::vector<uint32_t> offsets(tocCount);
    for (std::size_t i = 0; i < tocCount; ++i) {
        offsets[i] = readU32LE(tocRaw.data() + i * 4u);
    }

    // Parse <dbName>.txt ligne par ligne (index ligne == index dans offsets)
    std::ifstream txtFs(txtPath, std::ios::binary);
    if (!txtFs) {
        return false;
    }

    m_datPath = datPath;
    m_datSize = datSize;
    m_entries.reserve(tocCount);

    std::string line;
    std::size_t lineIndex = 0;
    while (std::getline(txtFs, line)) {
        const std::string trimmed = trimWhitespace(line);
        if (lineIndex < tocCount && !trimmed.empty() && trimmed.front() == '"') {
            const auto closeQuote = trimmed.find('"', 1u);
            if (closeQuote != std::string::npos && closeQuote > 1u) {
                TexDbRecord rec{};
                rec.name = trimmed.substr(1u, closeQuote - 1u);
                rec.tocIndex = static_cast<uint32_t>(lineIndex);
                rec.dataOffset = offsets[lineIndex];

                // Gère les alias Mobile TexDB : "Grass_32" "affiliate=Grass_128HV" (offset == 0xFFFFFFFF)
                const auto affPos = trimmed.find("affiliate=", closeQuote + 1u);
                if (affPos != std::string::npos) {
                    const std::size_t valStart = affPos + 10u;
                    std::size_t valEnd = trimmed.find_first_of("\" \t\r\n", valStart);
                    if (valEnd == std::string::npos) {
                        valEnd = trimmed.size();
                    }
                    if (valEnd > valStart) {
                        rec.affiliateLower = toLowerAscii(trimmed.substr(valStart, valEnd - valStart));
                    }
                }

                const std::string key = toLowerAscii(rec.name);
                if (!key.empty() && (rec.dataOffset < datSize || !rec.affiliateLower.empty())) {
                    m_entries.emplace(key, std::move(rec));
                }
            }
        }
        ++lineIndex;
    }

    return !m_entries.empty();
}

void MobileTexDb::close() {
    std::lock_guard<std::mutex> lock(m_ioMutex);
    m_datPath.clear();
    m_datSize = 0;
    m_entries.clear();
}

bool MobileTexDb::hasTexture(const std::string& nameLower) const {
    return m_entries.find(nameLower) != m_entries.end();
}

bool MobileTexDb::loadTextureRgba(const std::string& nameLower, RwRgbaTexture& outTexture) const {
    outTexture = RwRgbaTexture{};
    auto it = m_entries.find(nameLower);
    if (it == m_entries.end()) {
        return false;
    }

    // Suit les chaînes "affiliate=..." (avec garde-fou anti-cycle)
    int hops = 0;
    while (it->second.dataOffset >= m_datSize && !it->second.affiliateLower.empty() && hops++ < 8) {
        auto nextIt = m_entries.find(it->second.affiliateLower);
        if (nextIt == m_entries.end()) {
            return false;
        }
        it = nextIt;
    }

    const TexDbRecord& rec = it->second;
    if (rec.dataOffset >= m_datSize || static_cast<uint64_t>(rec.dataOffset) + 16u > m_datSize) {
        return false;
    }

    uint8_t header[16]{};
    std::vector<uint8_t> payload;
    uint32_t glFormat = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    bool hasMips = false;
    uint32_t rleMarker = 0;

    {
        std::lock_guard<std::mutex> lock(m_ioMutex);
        std::ifstream ifs(m_datPath, std::ios::binary);
        if (!ifs) {
            return false;
        }
        ifs.seekg(static_cast<std::streamoff>(rec.dataOffset), std::ios::beg);
        ifs.read(reinterpret_cast<char*>(header), sizeof(header));
        if (!ifs) {
            return false;
        }
        const uint32_t u0 = readU32LE(header + 0u);
        const uint32_t u1 = readU32LE(header + 4u);
        const uint32_t dataLen = readU32LE(header + 8u);
        rleMarker = readU32LE(header + 12u);

        glFormat = (u0 >> 16u) & 0xFFFFu;
        width = u1 & 0xFFFFu;
        height = (u1 >> 16u) & 0x7FFFu;
        hasMips = ((u1 >> 31u) & 1u) != 0u;

        if (width == 0 || height == 0 || width > 4096u || height > 4096u || dataLen <= 4u) {
            return false;
        }
        const std::size_t payloadBytes = static_cast<std::size_t>(dataLen - 4u);
        if (static_cast<uint64_t>(rec.dataOffset) + 16u + payloadBytes > m_datSize ||
            payloadBytes > 32u * 1024u * 1024u) {
            return false;
        }
        payload.resize(payloadBytes);
        ifs.read(reinterpret_cast<char*>(payload.data()), static_cast<std::streamsize>(payloadBytes));
        if (!ifs) {
            return false;
        }
    }

    const bool isDxt1Rgb   = (glFormat == kGlCompressedRgbDxt1);
    const bool isDxt1Rgba  = (glFormat == kGlCompressedRgbaDxt1);
    const bool isDxt3      = (glFormat == kGlCompressedRgbaDxt3);
    const bool isDxt5      = (glFormat == kGlCompressedRgbaDxt5);
    const bool isRgb565    = (glFormat == kGlUnsignedShort565);
    const bool isRgba8888  = (glFormat == kGlUnsignedByteRgba);
    if (!isDxt1Rgb && !isDxt1Rgba && !isDxt3 && !isDxt5 && !isRgb565 && !isRgba8888) {
        return false;
    }

    std::size_t rleBlockBytes = 8u;
    std::size_t mip0Bytes = 0;
    std::size_t fullChainBytes = 0;
    if (isRgb565) {
        // Vérifié sur gta3.dxt.dat (145 textures 0x8363 : pool_table_cloth, radar00..143) -> bloc RLE de 4 octets
        rleBlockBytes = 4u;
        mip0Bytes = static_cast<std::size_t>(width) * height * 2u;
        fullChainBytes = computeUncompressedMipChainBytes(width, height, hasMips, 2u) + 4u;
    } else if (isRgba8888) {
        rleBlockBytes = 4u;
        mip0Bytes = static_cast<std::size_t>(width) * height * 4u;
        fullChainBytes = computeUncompressedMipChainBytes(width, height, hasMips, 4u) + 4u;
    } else {
        rleBlockBytes = (isDxt3 || isDxt5) ? 16u : 8u;
        const std::size_t mip0Blocks =
            std::max<std::size_t>(1u, (width + 3u) / 4u) *
            std::max<std::size_t>(1u, (height + 3u) / 4u);
        mip0Bytes = mip0Blocks * rleBlockBytes;
        fullChainBytes = computeMipChainBytes(width, height, hasMips, rleBlockBytes);
    }

    std::vector<uint8_t> decodedBuf;
    const uint8_t* mip0Ptr = nullptr;
    if (rleMarker == 0u) {
        if (payload.size() < mip0Bytes) {
            return false;
        }
        mip0Ptr = payload.data();
    } else {
        decodedBuf = decompressTexDbBlockRle(
            payload.data(),
            payload.size(),
            static_cast<uint8_t>(rleMarker & 0xFFu),
            rleBlockBytes,
            std::max(fullChainBytes, mip0Bytes));
        if (decodedBuf.size() < mip0Bytes) {
            return false;
        }
        mip0Ptr = decodedBuf.data();
    }

    outTexture.name = rec.name;
    outTexture.width = width;
    outTexture.height = height;
    if (isDxt1Rgb) {
        outTexture.hasAlpha = false;
        decodeDxt1ToRgba(mip0Ptr, width, height, false, outTexture.rgba);
    } else if (isDxt1Rgba) {
        outTexture.hasAlpha = true;
        decodeDxt1ToRgba(mip0Ptr, width, height, true, outTexture.rgba);
    } else if (isDxt3) {
        outTexture.hasAlpha = true;
        decodeDxt3ToRgba(mip0Ptr, width, height, outTexture.rgba);
    } else if (isDxt5) {
        outTexture.hasAlpha = true;
        decodeDxt5ToRgba(mip0Ptr, width, height, outTexture.rgba);
    } else if (isRgb565) {
        outTexture.hasAlpha = false;
        decodeRgb565ToRgba(mip0Ptr, width, height, outTexture.rgba);
    } else {
        outTexture.hasAlpha = true;
        outTexture.rgba.assign(mip0Ptr, mip0Ptr + mip0Bytes);
    }
    return !outTexture.rgba.empty();
}

}  // namespace mta_port::rw
