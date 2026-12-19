/*****************************************************************************
 *  mta_port/renderware — Implémentation parseur DFF (PC & Mobile OpenGL ES Native)
 *  Licence : GNU GPLv3
 *****************************************************************************/
#include "mta_port/dff_parser.hpp"
#include "mta_port/rw_path_util.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace mta_port::rw {

namespace {

constexpr uint32_t kRwStruct       = 0x0001u;
constexpr uint32_t kRwString       = 0x0002u;
constexpr uint32_t kRwExtension    = 0x0003u;
constexpr uint32_t kRwTexture      = 0x0006u;
constexpr uint32_t kRwMaterial     = 0x0007u;
constexpr uint32_t kRwMaterialList = 0x0008u;
constexpr uint32_t kRwFrameList    = 0x000Eu;
constexpr uint32_t kRwGeometry     = 0x000Fu;
constexpr uint32_t kRwClump        = 0x0010u;
constexpr uint32_t kRwAtomic       = 0x0014u;
constexpr uint32_t kRwGeometryList = 0x001Au;
constexpr uint32_t kRwSkinPlg      = 0x0116u;
constexpr uint32_t kRwHAnimPlg     = 0x011Eu;
constexpr uint32_t kRwBinMeshPlg   = 0x050Eu;
constexpr uint32_t kRwNativeData   = 0x0510u;

constexpr uint32_t kRpGeomTristrip  = 0x00000001u;
constexpr uint32_t kRpGeomPositions = 0x00000002u;
constexpr uint32_t kRpGeomTextured  = 0x00000004u;
constexpr uint32_t kRpGeomPrelit    = 0x00000008u;
constexpr uint32_t kRpGeomNormals   = 0x00000010u;
constexpr uint32_t kRpGeomTextured2 = 0x00000080u;
constexpr uint32_t kRpGeomNative    = 0x01000000u;

uint32_t readU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

int32_t readI32LE(const uint8_t* p) {
    return static_cast<int32_t>(readU32LE(p));
}

uint16_t readU16LE(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) |
           static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8u);
}

int16_t readI16LE(const uint8_t* p) {
    return static_cast<int16_t>(readU16LE(p));
}

float readF32LE(const uint8_t* p) {
    const uint32_t bits = readU32LE(p);
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

struct ChunkHeader {
    uint32_t type{0};
    uint32_t size{0};
    uint32_t version{0};
    std::size_t dataOffset{0};
    std::size_t nextOffset{0};
};

bool readChunkHeader(const uint8_t* buf, std::size_t bufEnd, std::size_t pos, ChunkHeader& out) {
    if (pos + 12u > bufEnd) {
        return false;
    }
    out.type = readU32LE(buf + pos);
    out.size = readU32LE(buf + pos + 4u);
    out.version = readU32LE(buf + pos + 8u);
    if (out.type == 0 && out.size == 0) {
        return false;
    }
    out.dataOffset = pos + 12u;
    if (out.dataOffset + out.size > bufEnd) {
        return false;
    }
    out.nextOffset = out.dataOffset + out.size;
    return true;
}

struct RwFrameNode {
    std::array<float, 9> rot{1, 0, 0, 0, 1, 0, 0, 0, 1};
    std::array<float, 3> pos{0, 0, 0};
    int32_t parent{-1};
    int32_t boneId{-1};
};

struct Mat4x4 {
    // Column-major 4x4: m[col * 4 + row]
    std::array<float, 16> m{
        1, 0, 0, 0,
        0, 1, 0, 0,
        0, 0, 1, 0,
        0, 0, 0, 1
    };
};

Mat4x4 fromFrame(const RwFrameNode& f) {
    Mat4x4 out{};
    // RW FrameList stocke right(3), up(3), at(3), pos(3)
    out.m[0] = f.rot[0]; out.m[1] = f.rot[1]; out.m[2]  = f.rot[2]; out.m[3]  = 0.0f;
    out.m[4] = f.rot[3]; out.m[5] = f.rot[4]; out.m[6]  = f.rot[5]; out.m[7]  = 0.0f;
    out.m[8] = f.rot[6]; out.m[9] = f.rot[7]; out.m[10] = f.rot[8]; out.m[11] = 0.0f;
    out.m[12] = f.pos[0]; out.m[13] = f.pos[1]; out.m[14] = f.pos[2]; out.m[15] = 1.0f;
    return out;
}

Mat4x4 mulMat4(const Mat4x4& a, const Mat4x4& b) {
    Mat4x4 r{};
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            r.m[c * 4 + row] =
                a.m[0 * 4 + row] * b.m[c * 4 + 0] +
                a.m[1 * 4 + row] * b.m[c * 4 + 1] +
                a.m[2 * 4 + row] * b.m[c * 4 + 2] +
                a.m[3 * 4 + row] * b.m[c * 4 + 3];
        }
    }
    return r;
}

struct ParsedMaterial {
    std::array<uint8_t, 4> diffuse{255, 255, 255, 255};
    std::string textureName;
};

struct ParsedGeometry {
    std::vector<RwVertex> vertices;
    std::vector<ParsedMaterial> materials;
    std::vector<RwSubMesh> subMeshes;
    std::vector<std::array<uint8_t, 4>> boneIndices;
    std::vector<std::array<float, 4>> boneWeights;
    std::vector<std::array<float, 16>> invBindMatrices;
    std::array<float, 3> boundCenter{0.0f, 0.0f, 0.0f};
    float boundRadius{1.0f};
    bool isMobileNative{false};
};

struct ParsedAtomic {
    int32_t frameIndex{-1};
    int32_t geometryIndex{-1};
};

std::string readRwStringChunk(const uint8_t* buf, std::size_t start, std::size_t end) {
    std::size_t len = 0;
    while (start + len < end && buf[start + len] != '\0') {
        ++len;
    }
    return std::string(reinterpret_cast<const char*>(buf + start), len);
}

ParsedMaterial parseMaterial(const uint8_t* buf, std::size_t start, std::size_t end) {
    ParsedMaterial mat{};
    std::size_t pos = start;
    ChunkHeader ch{};
    while (readChunkHeader(buf, end, pos, ch)) {
        if (ch.type == kRwStruct && ch.size >= 8u) {
            // flags(4), color RGBA(4)
            mat.diffuse[0] = buf[ch.dataOffset + 4u];
            mat.diffuse[1] = buf[ch.dataOffset + 5u];
            mat.diffuse[2] = buf[ch.dataOffset + 6u];
            mat.diffuse[3] = buf[ch.dataOffset + 7u];
        } else if (ch.type == kRwTexture) {
            // Premier RwString = nom de la texture diffuse
            std::size_t tpos = ch.dataOffset;
            ChunkHeader tch{};
            while (readChunkHeader(buf, ch.nextOffset, tpos, tch)) {
                if (tch.type == kRwString) {
                    mat.textureName = readRwStringChunk(buf, tch.dataOffset, tch.nextOffset);
                    break;
                }
                tpos = tch.nextOffset;
            }
        }
        pos = ch.nextOffset;
    }
    return mat;
}

void parseBinMesh(
    const uint8_t* buf,
    std::size_t start,
    std::size_t size,
    uint32_t vertexCount,
    const std::vector<ParsedMaterial>& materials,
    std::vector<RwSubMesh>& outSubMeshes) {
    if (size < 12u) {
        return;
    }
    const uint32_t bmFlags = readU32LE(buf + start + 0u);
    const uint32_t numSplits = readU32LE(buf + start + 4u);
    const uint32_t totalIndices = readU32LE(buf + start + 8u);
    if (numSplits == 0 || numSplits > 4096u) {
        return;
    }

    const bool isTriStrip = (bmFlags & 1u) != 0u;
    const std::size_t expectedU16 = 12u + static_cast<std::size_t>(numSplits) * 8u + static_cast<std::size_t>(totalIndices) * 2u;
    const std::size_t expectedU32 = 12u + static_cast<std::size_t>(numSplits) * 8u + static_cast<std::size_t>(totalIndices) * 4u;

    bool useU16 = false;
    if (size == expectedU16) {
        useU16 = true;
    } else if (size == expectedU32) {
        useU16 = false;
    } else if (size >= expectedU16 && size < expectedU32) {
        useU16 = true;
    }

    std::size_t cursor = start + 12u;
    const std::size_t end = start + size;
    const std::size_t idxBytes = useU16 ? 2u : 4u;

    for (uint32_t s = 0; s < numSplits; ++s) {
        if (cursor + 8u > end) {
            break;
        }
        const uint32_t count = readU32LE(buf + cursor);
        const uint32_t matIdx = readU32LE(buf + cursor + 4u);
        cursor += 8u;

        if (cursor + static_cast<std::size_t>(count) * idxBytes > end) {
            break;
        }

        std::vector<uint32_t> rawIdx;
        rawIdx.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            const uint32_t v = useU16
                ? static_cast<uint32_t>(readU16LE(buf + cursor + static_cast<std::size_t>(i) * 2u))
                : readU32LE(buf + cursor + static_cast<std::size_t>(i) * 4u);
            rawIdx.push_back(v);
        }
        cursor += static_cast<std::size_t>(count) * idxBytes;

        RwSubMesh sm{};
        sm.materialIndex = static_cast<int>(matIdx);
        if (matIdx < materials.size()) {
            sm.textureName = materials[matIdx].textureName;
            sm.textureNameLower = toLowerAscii(sm.textureName);
            sm.diffuse = materials[matIdx].diffuse;
        }

        if (isTriStrip) {
            if (rawIdx.size() >= 3u) {
                sm.indices.reserve((rawIdx.size() - 2u) * 3u);
                for (std::size_t i = 0; i + 2u < rawIdx.size(); ++i) {
                    const uint32_t a = rawIdx[i];
                    const uint32_t b = (i & 1u) ? rawIdx[i + 2u] : rawIdx[i + 1u];
                    const uint32_t c = (i & 1u) ? rawIdx[i + 1u] : rawIdx[i + 2u];
                    if (a == b || b == c || a == c) {
                        continue;
                    }
                    if (a < vertexCount && b < vertexCount && c < vertexCount) {
                        sm.indices.push_back(a);
                        sm.indices.push_back(b);
                        sm.indices.push_back(c);
                    }
                }
            }
        } else {
            sm.indices.reserve(rawIdx.size());
            for (std::size_t i = 0; i + 2u < rawIdx.size(); i += 3u) {
                const uint32_t a = rawIdx[i];
                const uint32_t b = rawIdx[i + 1u];
                const uint32_t c = rawIdx[i + 2u];
                if (a < vertexCount && b < vertexCount && c < vertexCount) {
                    sm.indices.push_back(a);
                    sm.indices.push_back(b);
                    sm.indices.push_back(c);
                }
            }
        }

        if (!sm.indices.empty()) {
            outSubMeshes.push_back(std::move(sm));
        }
    }
}

bool parseSkinPlg(
    const uint8_t* buf,
    std::size_t start,
    std::size_t size,
    uint32_t numVerts,
    ParsedGeometry& geom) {
    if (size < 20u) {
        return false;
    }
    // 1. Format Mobile OpenGL ES (vérifié sur fam1.dff, ryder.dff, sweet.dff) :
    //    Struct(0x0001) { uint32 platformId (2), uint32 numBones, float[16] invBind[numBones] }
    const uint32_t innerType = readU32LE(buf + start + 0u);
    const uint32_t innerSize = readU32LE(buf + start + 4u);
    if (innerType == kRwStruct && 12u + innerSize <= size && innerSize >= 8u) {
        const uint32_t platformId = readU32LE(buf + start + 12u);
        const uint32_t numBones = readU32LE(buf + start + 16u);
        if (platformId == 2u && numBones > 0u && numBones <= 128u &&
            20u + static_cast<std::size_t>(numBones) * 64u <= size) {
            geom.invBindMatrices.resize(numBones);
            for (uint32_t b = 0; b < numBones; ++b) {
                const uint8_t* mp = buf + start + 20u + static_cast<std::size_t>(b) * 64u;
                for (int k = 0; k < 16; ++k) {
                    geom.invBindMatrices[b][k] = readF32LE(mp + static_cast<std::size_t>(k) * 4u);
                }
                // RenderWare encode des flags dans m[3], m[7], m[11] : forcer la ligne affine (0,0,0,1)
                geom.invBindMatrices[b][3] = 0.0f;
                geom.invBindMatrices[b][7] = 0.0f;
                geom.invBindMatrices[b][11] = 0.0f;
                geom.invBindMatrices[b][15] = 1.0f;
            }
            return true;
        }
    }

    // 2. Format PC standard RenderWare 3.6 :
    //    uint8 numBones, uint8 numUsedBones, uint8 maxWeights, uint8 pad, uint8 usedBones[numUsedBones],
    //    uint8 vertexBoneIndices[numVerts*4], float vertexBoneWeights[numVerts*4], float invBind[numBones*16]
    const uint8_t numBones = buf[start + 0u];
    const uint8_t numUsed = buf[start + 1u];
    if (numBones > 0u && numBones <= 128u && numVerts > 0u && numVerts <= 100000u) {
        const std::size_t idxOff = 4u + static_cast<std::size_t>(numUsed);
        const std::size_t wOff = idxOff + static_cast<std::size_t>(numVerts) * 4u;
        const std::size_t matOff = wOff + static_cast<std::size_t>(numVerts) * 16u;
        const std::size_t need = matOff + static_cast<std::size_t>(numBones) * 64u;
        if (need <= size) {
            geom.boneIndices.resize(numVerts);
            geom.boneWeights.resize(numVerts);
            for (uint32_t v = 0; v < numVerts; ++v) {
                for (int k = 0; k < 4; ++k) {
                    geom.boneIndices[v][k] = buf[start + idxOff + static_cast<std::size_t>(v) * 4u + k];
                    geom.boneWeights[v][k] = readF32LE(buf + start + wOff + (static_cast<std::size_t>(v) * 4u + k) * 4u);
                }
            }
            geom.invBindMatrices.resize(numBones);
            for (uint32_t b = 0; b < numBones; ++b) {
                const uint8_t* mp = buf + start + matOff + static_cast<std::size_t>(b) * 64u;
                for (int k = 0; k < 16; ++k) {
                    geom.invBindMatrices[b][k] = readF32LE(mp + static_cast<std::size_t>(k) * 4u);
                }
                geom.invBindMatrices[b][3] = 0.0f;
                geom.invBindMatrices[b][7] = 0.0f;
                geom.invBindMatrices[b][11] = 0.0f;
                geom.invBindMatrices[b][15] = 1.0f;
            }
            return true;
        }
    }
    return false;
}

bool parseMobileNativeData(
    const uint8_t* buf,
    std::size_t start,
    std::size_t declaredSize,
    std::size_t totalBufSize,
    uint32_t expectedVerts,
    std::vector<RwVertex>& outVertices,
    std::vector<std::array<uint8_t, 4>>& outBoneIndices,
    std::vector<std::array<float, 4>>& outBoneWeights,
    std::size_t& outConsumedSize) {
    outConsumedSize = declaredSize;
    if (declaredSize < 4u || start + 4u > totalBufSize) {
        return false;
    }
    const uint32_t numAttribs = readU32LE(buf + start);
    if (numAttribs == 0 || numAttribs > 16u) {
        return false;
    }
    const std::size_t headerBytes = 4u + static_cast<std::size_t>(numAttribs) * 24u;
    if (headerBytes >= declaredSize || start + headerBytes > totalBufSize) {
        return false;
    }

    struct AttribDesc {
        uint32_t usage{0};
        uint32_t dataType{0};
        uint32_t normalized{0};
        uint32_t components{0};
        uint32_t stride{0};
        uint32_t offset{0};
    };

    std::vector<AttribDesc> attribs(numAttribs);
    uint32_t stride = 0;
    for (uint32_t a = 0; a < numAttribs; ++a) {
        const uint8_t* p = buf + start + 4u + static_cast<std::size_t>(a) * 24u;
        attribs[a].usage      = readU32LE(p + 0u);
        attribs[a].dataType   = readU32LE(p + 4u);
        attribs[a].normalized = readU32LE(p + 8u);
        attribs[a].components = readU32LE(p + 12u);
        attribs[a].stride     = readU32LE(p + 16u);
        attribs[a].offset     = readU32LE(p + 20u);
        if (attribs[a].stride > stride) {
            stride = attribs[a].stride;
        }
    }
    if (stride == 0) {
        return false;
    }

    // Bug bien connu des DFF GTA:SA Mobile (War Drum) avec couleurs nocturnes (usage=6) :
    // l'en-tête 0x0510 (et ses chunks parents) sous-déclare la taille de (24 + 4*numVerts)
    // octets alors que l'intégralité du buffer de sommets suit bien dans le fichier .dff.
    std::size_t effectiveSize = declaredSize;
    if (expectedVerts > 0 && expectedVerts <= 500000u) {
        const std::size_t expectedPayload =
            headerBytes + static_cast<std::size_t>(expectedVerts) * static_cast<std::size_t>(stride);
        if (expectedPayload > declaredSize && start + expectedPayload <= totalBufSize) {
            effectiveSize = expectedPayload;
        }
    }
    outConsumedSize = effectiveSize;

    const std::size_t dataBytes = effectiveSize - headerBytes;
    const uint32_t availVerts = static_cast<uint32_t>(dataBytes / stride);
    const uint32_t vertCount = (expectedVerts > 0 && expectedVerts <= availVerts) ? expectedVerts : availVerts;
    if (vertCount == 0 || vertCount > 500000u) {
        return false;
    }

    outVertices.assign(vertCount, RwVertex{});
    bool hasSkinAttrs = false;
    for (const auto& attr : attribs) {
        if (attr.usage == 4u || attr.usage == 5u) {
            hasSkinAttrs = true;
            break;
        }
    }
    if (hasSkinAttrs) {
        outBoneIndices.assign(vertCount, std::array<uint8_t, 4>{0, 0, 0, 0});
        outBoneWeights.assign(vertCount, std::array<float, 4>{1.0f, 0.0f, 0.0f, 0.0f});
    }
    const uint8_t* vbase = buf + start + headerBytes;

    for (uint32_t v = 0; v < vertCount; ++v) {
        const uint8_t* vp = vbase + static_cast<std::size_t>(v) * stride;
        RwVertex& dst = outVertices[v];
        for (const auto& attr : attribs) {
            if (attr.offset >= stride) {
                continue;
            }
            const uint8_t* ap = vp + attr.offset;
            const std::size_t rem = stride - attr.offset;

            if (attr.usage == 0u) {
                // Position
                if (attr.dataType == 0u && rem >= 12u) {
                    dst.px = readF32LE(ap + 0u);
                    dst.py = readF32LE(ap + 4u);
                    dst.pz = readF32LE(ap + 8u);
                }
            } else if (attr.usage == 1u) {
                // TexCoord0
                if (attr.dataType == 3u && rem >= 4u) {
                    // int16 fixe / 512.0 (vérifié sur gta3.img Mobile)
                    dst.u = static_cast<float>(readI16LE(ap + 0u)) / 512.0f;
                    dst.v = static_cast<float>(readI16LE(ap + 2u)) / 512.0f;
                } else if (attr.dataType == 0u && rem >= 8u) {
                    dst.u = readF32LE(ap + 0u);
                    dst.v = readF32LE(ap + 4u);
                }
            } else if (attr.usage == 2u) {
                // Normal
                if (attr.dataType == 1u && rem >= 3u) {
                    dst.nx = static_cast<float>(static_cast<int8_t>(ap[0])) / 127.0f;
                    dst.ny = static_cast<float>(static_cast<int8_t>(ap[1])) / 127.0f;
                    dst.nz = static_cast<float>(static_cast<int8_t>(ap[2])) / 127.0f;
                } else if (attr.dataType == 0u && rem >= 12u) {
                    dst.nx = readF32LE(ap + 0u);
                    dst.ny = readF32LE(ap + 4u);
                    dst.nz = readF32LE(ap + 8u);
                }
            } else if (attr.usage == 3u) {
                // Color0 (day prelit RGBA)
                if (attr.dataType == 2u && rem >= 4u) {
                    dst.r = ap[0];
                    dst.g = ap[1];
                    dst.b = ap[2];
                    dst.a = ap[3];
                }
            } else if (attr.usage == 4u && hasSkinAttrs) {
                // BoneWeights (uint16/65535 pour fam1/ryder/smoke, uint8/255 pour fam2/sweet)
                if (attr.dataType == 4u && rem >= 8u) {
                    outBoneWeights[v][0] = static_cast<float>(readU16LE(ap + 0u)) / 65535.0f;
                    outBoneWeights[v][1] = static_cast<float>(readU16LE(ap + 2u)) / 65535.0f;
                    outBoneWeights[v][2] = static_cast<float>(readU16LE(ap + 4u)) / 65535.0f;
                    outBoneWeights[v][3] = static_cast<float>(readU16LE(ap + 6u)) / 65535.0f;
                } else if (attr.dataType == 2u && rem >= 4u) {
                    outBoneWeights[v][0] = static_cast<float>(ap[0]) / 255.0f;
                    outBoneWeights[v][1] = static_cast<float>(ap[1]) / 255.0f;
                    outBoneWeights[v][2] = static_cast<float>(ap[2]) / 255.0f;
                    outBoneWeights[v][3] = static_cast<float>(ap[3]) / 255.0f;
                } else if (attr.dataType == 0u && rem >= 16u) {
                    outBoneWeights[v][0] = readF32LE(ap + 0u);
                    outBoneWeights[v][1] = readF32LE(ap + 4u);
                    outBoneWeights[v][2] = readF32LE(ap + 8u);
                    outBoneWeights[v][3] = readF32LE(ap + 12u);
                }
            } else if (attr.usage == 5u && hasSkinAttrs) {
                // BoneIndices (4 x uint8)
                if (attr.dataType == 2u && rem >= 4u) {
                    outBoneIndices[v][0] = ap[0];
                    outBoneIndices[v][1] = ap[1];
                    outBoneIndices[v][2] = ap[2];
                    outBoneIndices[v][3] = ap[3];
                }
            }
        }
    }
    return true;
}

ParsedGeometry parseGeometry(
    const uint8_t* buf,
    std::size_t start,
    std::size_t end,
    std::size_t totalBufSize,
    std::size_t& outOverflowBytes) {
    outOverflowBytes = 0;
    ParsedGeometry geom{};
    uint32_t flags = 0;
    uint32_t numTris = 0;
    uint32_t numVerts = 0;
    std::vector<std::array<uint16_t, 4>> pcTris;  // v2, v1, matId, v3

    std::size_t pos = start;
    std::size_t geomEnd = end;
    ChunkHeader ch{};
    while (readChunkHeader(buf, geomEnd, pos, ch)) {
        if (ch.type == kRwStruct && ch.size >= 16u) {
            const uint8_t* s = buf + ch.dataOffset;
            flags = readU32LE(s + 0u);
            numTris = readU32LE(s + 4u);
            numVerts = readU32LE(s + 8u);
            // uint32 numMorphTargets = readU32LE(s + 12u);

            const bool isNative = (flags & kRpGeomNative) != 0u;
            geom.isMobileNative = isNative;

            std::size_t off = 16u;
            if (!isNative && numVerts > 0 && numVerts <= 500000u) {
                geom.vertices.assign(numVerts, RwVertex{});
                if ((flags & kRpGeomPrelit) != 0u && off + static_cast<std::size_t>(numVerts) * 4u <= ch.size) {
                    for (uint32_t i = 0; i < numVerts; ++i) {
                        geom.vertices[i].r = s[off + i * 4u + 0u];
                        geom.vertices[i].g = s[off + i * 4u + 1u];
                        geom.vertices[i].b = s[off + i * 4u + 2u];
                        geom.vertices[i].a = s[off + i * 4u + 3u];
                    }
                    off += static_cast<std::size_t>(numVerts) * 4u;
                }
                uint32_t numTexSets = (flags >> 16u) & 0xFFu;
                if (numTexSets == 0u) {
                    if (flags & kRpGeomTextured2) numTexSets = 2u;
                    else if (flags & kRpGeomTextured) numTexSets = 1u;
                }
                for (uint32_t ts = 0; ts < numTexSets; ++ts) {
                    if (off + static_cast<std::size_t>(numVerts) * 8u > ch.size) {
                        break;
                    }
                    if (ts == 0u) {
                        for (uint32_t i = 0; i < numVerts; ++i) {
                            geom.vertices[i].u = readF32LE(s + off + i * 8u + 0u);
                            geom.vertices[i].v = readF32LE(s + off + i * 8u + 4u);
                        }
                    }
                    off += static_cast<std::size_t>(numVerts) * 8u;
                }
                if (numTris > 0 && numTris <= 500000u && off + static_cast<std::size_t>(numTris) * 8u <= ch.size) {
                    pcTris.resize(numTris);
                    for (uint32_t t = 0; t < numTris; ++t) {
                        pcTris[t][0] = readU16LE(s + off + t * 8u + 0u); // v2
                        pcTris[t][1] = readU16LE(s + off + t * 8u + 2u); // v1
                        pcTris[t][2] = readU16LE(s + off + t * 8u + 4u); // matId
                        pcTris[t][3] = readU16LE(s + off + t * 8u + 6u); // v3
                    }
                    off += static_cast<std::size_t>(numTris) * 8u;
                }
            }

            // MorphTarget 0 : bounding sphere (16 bytes) + hasVertices(4) + hasNormals(4)
            if (off + 24u <= ch.size) {
                geom.boundCenter[0] = readF32LE(s + off + 0u);
                geom.boundCenter[1] = readF32LE(s + off + 4u);
                geom.boundCenter[2] = readF32LE(s + off + 8u);
                geom.boundRadius = readF32LE(s + off + 12u);
                const uint32_t hasPos = readU32LE(s + off + 16u);
                const uint32_t hasNorm = readU32LE(s + off + 20u);
                off += 24u;

                if (!isNative && hasPos != 0u && off + static_cast<std::size_t>(numVerts) * 12u <= ch.size) {
                    for (uint32_t i = 0; i < numVerts; ++i) {
                        geom.vertices[i].px = readF32LE(s + off + i * 12u + 0u);
                        geom.vertices[i].py = readF32LE(s + off + i * 12u + 4u);
                        geom.vertices[i].pz = readF32LE(s + off + i * 12u + 8u);
                    }
                    off += static_cast<std::size_t>(numVerts) * 12u;
                }
                if (!isNative && hasNorm != 0u && off + static_cast<std::size_t>(numVerts) * 12u <= ch.size) {
                    for (uint32_t i = 0; i < numVerts; ++i) {
                        geom.vertices[i].nx = readF32LE(s + off + i * 12u + 0u);
                        geom.vertices[i].ny = readF32LE(s + off + i * 12u + 4u);
                        geom.vertices[i].nz = readF32LE(s + off + i * 12u + 8u);
                    }
                }
            }
        } else if (ch.type == kRwMaterialList) {
            std::size_t mpos = ch.dataOffset;
            ChunkHeader mch{};
            while (readChunkHeader(buf, ch.nextOffset, mpos, mch)) {
                if (mch.type == kRwMaterial) {
                    geom.materials.push_back(parseMaterial(buf, mch.dataOffset, mch.nextOffset));
                }
                mpos = mch.nextOffset;
            }
        } else if (ch.type == kRwExtension) {
            std::size_t epos = ch.dataOffset;
            std::size_t extEnd = ch.nextOffset;
            ChunkHeader ech{};
            // Collecte les BinMesh et décode NativeData en gérant l'overflow War Drum (usage=6)
            std::vector<ChunkHeader> binMeshChunks;
            while (readChunkHeader(buf, extEnd, epos, ech)) {
                if (ech.type == kRwNativeData) {
                    std::size_t consumed = ech.size;
                    if (parseMobileNativeData(
                            buf, ech.dataOffset, ech.size, totalBufSize, numVerts,
                            geom.vertices, geom.boneIndices, geom.boneWeights, consumed)) {
                        geom.isMobileNative = true;
                        if (consumed > ech.size) {
                            const std::size_t overflow = consumed - ech.size;
                            outOverflowBytes += overflow;
                            extEnd = std::min(totalBufSize, extEnd + overflow);
                            geomEnd = std::min(totalBufSize, geomEnd + overflow);
                            epos = ech.dataOffset + consumed;
                            continue;
                        }
                    }
                } else if (ech.type == kRwSkinPlg) {
                    parseSkinPlg(buf, ech.dataOffset, ech.size, numVerts, geom);
                } else if (ech.type == kRwBinMeshPlg) {
                    binMeshChunks.push_back(ech);
                }
                epos = ech.nextOffset;
            }
            for (const auto& ec : binMeshChunks) {
                parseBinMesh(
                    buf, ec.dataOffset, ec.size,
                    static_cast<uint32_t>(geom.vertices.size()),
                    geom.materials, geom.subMeshes);
            }
            pos = extEnd;
            continue;
        }
        pos = ch.nextOffset;
    }

    // Fallback PC si pas de BinMesh PLG : construit les sous-maillages à partir de pcTris
    if (geom.subMeshes.empty() && !pcTris.empty() && !geom.vertices.empty()) {
        const std::size_t matCount = std::max<std::size_t>(1u, geom.materials.size());
        std::vector<RwSubMesh> buckets(matCount);
        for (std::size_t m = 0; m < matCount; ++m) {
            buckets[m].materialIndex = static_cast<int>(m);
            if (m < geom.materials.size()) {
                buckets[m].textureName = geom.materials[m].textureName;
                buckets[m].textureNameLower = toLowerAscii(buckets[m].textureName);
                buckets[m].diffuse = geom.materials[m].diffuse;
            }
        }
        const uint32_t vc = static_cast<uint32_t>(geom.vertices.size());
        for (const auto& t : pcTris) {
            const uint32_t v1 = t[1];
            const uint32_t v2 = t[0];
            const uint32_t v3 = t[3];
            const std::size_t m = (t[2] < matCount) ? t[2] : 0u;
            if (v1 < vc && v2 < vc && v3 < vc) {
                buckets[m].indices.push_back(v1);
                buckets[m].indices.push_back(v2);
                buckets[m].indices.push_back(v3);
            }
        }
        for (auto& sm : buckets) {
            if (!sm.indices.empty()) {
                geom.subMeshes.push_back(std::move(sm));
            }
        }
    }

    return geom;
}

}  // namespace

bool DffParser::parseClump(
    const uint8_t* data,
    std::size_t size,
    const std::string& modelName,
    RwMesh& outMesh) {
    outMesh = RwMesh{};
    outMesh.modelName = modelName;

    if (!data || size < 12u) {
        return false;
    }

    ChunkHeader clump{};
    if (!readChunkHeader(data, size, 0u, clump) || clump.type != kRwClump) {
        return false;
    }

    std::vector<RwFrameNode> frames;
    std::vector<std::pair<uint32_t, int32_t>> hanimBoneIdxToId;  // (boneIndex, boneId)
    std::vector<ParsedGeometry> geometries;
    std::vector<ParsedAtomic> atomics;

    std::size_t pos = clump.dataOffset;
    std::size_t clumpEnd = clump.nextOffset;
    ChunkHeader ch{};
    while (readChunkHeader(data, clumpEnd, pos, ch)) {
        if (ch.type == kRwFrameList) {
            std::size_t fpos = ch.dataOffset;
            ChunkHeader fch{};
            std::size_t extFrameIdx = 0;
            while (readChunkHeader(data, ch.nextOffset, fpos, fch)) {
                if (fch.type == kRwStruct && fch.size >= 4u) {
                    const uint32_t fcount = readU32LE(data + fch.dataOffset);
                    const std::size_t need = 4u + static_cast<std::size_t>(fcount) * 56u;
                    if (fcount <= 1024u && need <= fch.size) {
                        frames.resize(fcount);
                        for (uint32_t i = 0; i < fcount; ++i) {
                            const uint8_t* fp = data + fch.dataOffset + 4u + static_cast<std::size_t>(i) * 56u;
                            for (int k = 0; k < 9; ++k) {
                                frames[i].rot[k] = readF32LE(fp + static_cast<std::size_t>(k) * 4u);
                            }
                            frames[i].pos[0] = readF32LE(fp + 36u);
                            frames[i].pos[1] = readF32LE(fp + 40u);
                            frames[i].pos[2] = readF32LE(fp + 44u);
                            frames[i].parent = readI32LE(fp + 48u);
                        }
                    }
                } else if (fch.type == kRwExtension) {
                    // Extension de la frame extFrameIdx : lit HAnimPLG (0x011E) pour le squelette
                    std::size_t subPos = fch.dataOffset;
                    ChunkHeader subCh{};
                    while (readChunkHeader(data, fch.nextOffset, subPos, subCh)) {
                        if (subCh.type == kRwHAnimPlg && subCh.size >= 12u) {
                            const int32_t nodeId = readI32LE(data + subCh.dataOffset + 4u);
                            const uint32_t nodeCount = readU32LE(data + subCh.dataOffset + 8u);
                            if (extFrameIdx < frames.size()) {
                                frames[extFrameIdx].boneId = nodeId;
                            }
                            if (nodeCount > 0u && nodeCount <= 256u &&
                                20u + static_cast<std::size_t>(nodeCount) * 12u <= subCh.size) {
                                hanimBoneIdxToId.clear();
                                hanimBoneIdxToId.reserve(nodeCount);
                                for (uint32_t bi = 0; bi < nodeCount; ++bi) {
                                    const uint8_t* bp = data + subCh.dataOffset + 20u + static_cast<std::size_t>(bi) * 12u;
                                    const int32_t bId = readI32LE(bp + 0u);
                                    const uint32_t bIdx = readU32LE(bp + 4u);
                                    hanimBoneIdxToId.emplace_back(bIdx, bId);
                                }
                            }
                        }
                        subPos = subCh.nextOffset;
                    }
                    ++extFrameIdx;
                }
                fpos = fch.nextOffset;
            }
        } else if (ch.type == kRwGeometryList) {
            std::size_t gpos = ch.dataOffset;
            std::size_t glistEnd = ch.nextOffset;
            ChunkHeader gch{};
            while (readChunkHeader(data, glistEnd, gpos, gch)) {
                if (gch.type == kRwGeometry) {
                    std::size_t geomOverflow = 0;
                    geometries.push_back(parseGeometry(data, gch.dataOffset, gch.nextOffset, size, geomOverflow));
                    if (geomOverflow > 0) {
                        glistEnd = std::min(size, glistEnd + geomOverflow);
                        clumpEnd = std::min(size, clumpEnd + geomOverflow);
                        gpos = std::min(size, gch.nextOffset + geomOverflow);
                        continue;
                    }
                }
                gpos = gch.nextOffset;
            }
            pos = glistEnd;
            continue;
        } else if (ch.type == kRwAtomic) {
            std::size_t apos = ch.dataOffset;
            ChunkHeader ach{};
            while (readChunkHeader(data, ch.nextOffset, apos, ach)) {
                if (ach.type == kRwStruct && ach.size >= 8u) {
                    ParsedAtomic at{};
                    at.frameIndex = readI32LE(data + ach.dataOffset + 0u);
                    at.geometryIndex = readI32LE(data + ach.dataOffset + 4u);
                    atomics.push_back(at);
                    break;
                }
                apos = ach.nextOffset;
            }
        }
        pos = ch.nextOffset;
    }

    if (geometries.empty()) {
        return false;
    }

    // Calcule la matrice hiérarchique de chaque frame
    std::vector<Mat4x4> frameWorld(frames.size());
    for (std::size_t i = 0; i < frames.size(); ++i) {
        Mat4x4 acc = fromFrame(frames[i]);
        int32_t p = frames[i].parent;
        int guard = 0;
        while (p >= 0 && static_cast<std::size_t>(p) < frames.size() && guard++ < 32) {
            acc = mulMat4(fromFrame(frames[static_cast<std::size_t>(p)]), acc);
            p = frames[static_cast<std::size_t>(p)].parent;
        }
        frameWorld[i] = acc;
    }

    // Si aucun atomic explicite, utilise chaque géométrie avec l'identité
    if (atomics.empty()) {
        for (std::size_t gi = 0; gi < geometries.size(); ++gi) {
            atomics.push_back(ParsedAtomic{-1, static_cast<int32_t>(gi)});
        }
    }

    float minX = 1e9f, minY = 1e9f, minZ = 1e9f;
    float maxX = -1e9f, maxY = -1e9f, maxZ = -1e9f;

    for (const auto& at : atomics) {
        if (at.geometryIndex < 0 || static_cast<std::size_t>(at.geometryIndex) >= geometries.size()) {
            continue;
        }
        const auto& g = geometries[static_cast<std::size_t>(at.geometryIndex)];
        if (g.vertices.empty() || g.subMeshes.empty()) {
            continue;
        }
        if (g.isMobileNative) {
            outMesh.isMobileNative = true;
        }

        const bool geomHasSkin =
            !g.invBindMatrices.empty() &&
            g.boneIndices.size() == g.vertices.size() &&
            g.boneWeights.size() == g.vertices.size() &&
            !frames.empty() &&
            !hanimBoneIdxToId.empty();

        // Pour un maillage skinné (personnage GTA:SA), les sommets restent dans l'espace bind-pose
        // afin que worldMat[bone] * invBind[bone] * vertex produise la pose debout exacte.
        const bool hasXf = !geomHasSkin && (at.frameIndex >= 0 && static_cast<std::size_t>(at.frameIndex) < frameWorld.size());
        const Mat4x4 xf = hasXf ? frameWorld[static_cast<std::size_t>(at.frameIndex)] : Mat4x4{};

        const uint32_t baseVertex = static_cast<uint32_t>(outMesh.vertices.size());
        outMesh.vertices.reserve(outMesh.vertices.size() + g.vertices.size());

        for (const auto& v : g.vertices) {
            RwVertex tv = v;
            if (hasXf) {
                tv.px = xf.m[0] * v.px + xf.m[4] * v.py + xf.m[8]  * v.pz + xf.m[12];
                tv.py = xf.m[1] * v.px + xf.m[5] * v.py + xf.m[9]  * v.pz + xf.m[13];
                tv.pz = xf.m[2] * v.px + xf.m[6] * v.py + xf.m[10] * v.pz + xf.m[14];
                tv.nx = xf.m[0] * v.nx + xf.m[4] * v.ny + xf.m[8]  * v.nz;
                tv.ny = xf.m[1] * v.nx + xf.m[5] * v.ny + xf.m[9]  * v.nz;
                tv.nz = xf.m[2] * v.nx + xf.m[6] * v.ny + xf.m[10] * v.nz;
            }
            minX = std::min(minX, tv.px); maxX = std::max(maxX, tv.px);
            minY = std::min(minY, tv.py); maxY = std::max(maxY, tv.py);
            minZ = std::min(minZ, tv.pz); maxZ = std::max(maxZ, tv.pz);
            outMesh.vertices.push_back(tv);
        }

        if (geomHasSkin && outMesh.skin.frames.empty()) {
            outMesh.skin.frames.resize(frames.size());
            for (std::size_t fi = 0; fi < frames.size(); ++fi) {
                outMesh.skin.frames[fi].parent = frames[fi].parent;
                outMesh.skin.frames[fi].boneId = frames[fi].boneId;
                outMesh.skin.frames[fi].restLocal = fromFrame(frames[fi]).m;
            }
            outMesh.skin.invBindMatrices = g.invBindMatrices;
            outMesh.skin.boneIdxToFrame.assign(g.invBindMatrices.size(), 0);
            for (const auto& [bIdx, bId] : hanimBoneIdxToId) {
                if (bIdx >= outMesh.skin.boneIdxToFrame.size()) continue;
                for (std::size_t fi = 0; fi < frames.size(); ++fi) {
                    if (frames[fi].boneId == bId) {
                        outMesh.skin.boneIdxToFrame[bIdx] = static_cast<int32_t>(fi);
                        break;
                    }
                }
            }
            outMesh.skin.vertexBoneIndices = g.boneIndices;
            outMesh.skin.vertexBoneWeights = g.boneWeights;
        }

        for (const auto& sm : g.subMeshes) {
            RwSubMesh shifted = sm;
            for (uint32_t& idx : shifted.indices) {
                idx += baseVertex;
            }
            outMesh.subMeshes.push_back(std::move(shifted));
        }
    }

    if (!outMesh.vertices.empty()) {
        outMesh.boundCenter[0] = 0.5f * (minX + maxX);
        outMesh.boundCenter[1] = 0.5f * (minY + maxY);
        outMesh.boundCenter[2] = 0.5f * (minZ + maxZ);
        const float dx = maxX - outMesh.boundCenter[0];
        const float dy = maxY - outMesh.boundCenter[1];
        const float dz = maxZ - outMesh.boundCenter[2];
        outMesh.boundRadius = std::max(0.1f, std::sqrt(dx * dx + dy * dy + dz * dz));
    }

    return !outMesh.vertices.empty() && !outMesh.subMeshes.empty();
}

}  // namespace mta_port::rw
