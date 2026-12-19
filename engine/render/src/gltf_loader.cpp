#include "nexus/render/gltf_loader.hpp"
#include "nexus/config/json.hpp"

#include <cstring>
#include <fstream>

namespace nexus::render {

namespace {

constexpr std::uint32_t kGlbMagic = 0x46546C67U; // "glTF"
constexpr std::uint32_t kChunkJson = 0x4E4F534AU; // "JSON"
constexpr std::uint32_t kChunkBin  = 0x004E4942U; // "BIN\0"

std::uint32_t readU32LE(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8U) |
           (static_cast<std::uint32_t>(p[2]) << 16U) |
           (static_cast<std::uint32_t>(p[3]) << 24U);
}

std::uint16_t readU16LE(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0]) |
           static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8U);
}

float readF32LE(const std::uint8_t* p) noexcept {
    const std::uint32_t bits = readU32LE(p);
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(float));
    return f;
}

} // namespace

core::Result<MeshData> GltfLoader::loadGlbFromFile(const std::string& filePath) {
    std::ifstream ifs(filePath, std::ios::binary | std::ios::ate);
    if (!ifs) {
        return core::Result<MeshData>::failure("Cannot open GLB file: " + filePath);
    }
    const auto sz = ifs.tellg();
    if (sz < 12) {
        return core::Result<MeshData>::failure("GLB file too small: " + filePath);
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sz));
    if (!ifs.read(reinterpret_cast<char*>(bytes.data()), sz)) {
        return core::Result<MeshData>::failure("Failed reading GLB file: " + filePath);
    }
    return loadGlbFromMemory(bytes.data(), bytes.size());
}

core::Result<MeshData> GltfLoader::loadGlbFromMemory(const std::uint8_t* data, std::size_t size) {
    if (!data || size < 20) {
        return core::Result<MeshData>::failure("GLB buffer too small");
    }
    if (readU32LE(data) != kGlbMagic) {
        return core::Result<MeshData>::failure("Invalid glTF 2.0 binary magic");
    }
    const std::uint32_t version = readU32LE(data + 4);
    if (version != 2U) {
        return core::Result<MeshData>::failure("Unsupported glTF version (expected 2)");
    }
    const std::uint32_t declaredLength = readU32LE(data + 8);
    if (declaredLength > size) {
        return core::Result<MeshData>::failure("GLB truncated compared to header length");
    }

    std::string_view jsonSlice{};
    const std::uint8_t* binPtr = nullptr;
    std::size_t binSize = 0;

    std::size_t offset = 12;
    while (offset + 8 <= declaredLength) {
        const std::uint32_t chunkLen = readU32LE(data + offset);
        const std::uint32_t chunkType = readU32LE(data + offset + 4);
        offset += 8;
        if (offset + chunkLen > declaredLength) {
            return core::Result<MeshData>::failure("GLB chunk exceeds buffer bounds");
        }
        if (chunkType == kChunkJson && jsonSlice.empty()) {
            jsonSlice = std::string_view(reinterpret_cast<const char*>(data + offset), chunkLen);
        } else if (chunkType == kChunkBin && binPtr == nullptr) {
            binPtr = data + offset;
            binSize = chunkLen;
        }
        offset += chunkLen;
    }

    if (jsonSlice.empty() || !binPtr) {
        return core::Result<MeshData>::failure("GLB missing JSON or BIN chunk");
    }

    auto parsed = config::JsonValue::parse(jsonSlice);
    if (!parsed.ok) {
        return core::Result<MeshData>::failure("GLB JSON error: " + parsed.error);
    }

    const auto& root = parsed.value;
    const auto& meshes = root.get("meshes").asArray();
    const auto& accessors = root.get("accessors").asArray();
    const auto& bufferViews = root.get("bufferViews").asArray();
    if (meshes.empty() || accessors.empty() || bufferViews.empty()) {
        return core::Result<MeshData>::failure("GLB contains no meshes/accessors/bufferViews");
    }

    const auto& meshObj = meshes[0];
    const auto& prims = meshObj.get("primitives").asArray();
    if (prims.empty()) {
        return core::Result<MeshData>::failure("GLB mesh has no primitives");
    }
    const auto& prim = prims[0];
    const auto& attrs = prim.get("attributes");
    if (!attrs.hasKey("POSITION")) {
        return core::Result<MeshData>::failure("GLB primitive missing POSITION attribute");
    }

    auto extractViewSlice = [&](int accessorIdx, const std::uint8_t*& ptrOut, std::size_t& countOut,
                                std::size_t& strideOut, int& compTypeOut) -> bool {
        if (accessorIdx < 0 || static_cast<std::size_t>(accessorIdx) >= accessors.size()) return false;
        const auto& acc = accessors[static_cast<std::size_t>(accessorIdx)];
        const int bvIdx = acc.get("bufferView").asInt(-1);
        if (bvIdx < 0 || static_cast<std::size_t>(bvIdx) >= bufferViews.size()) return false;
        const auto& bv = bufferViews[static_cast<std::size_t>(bvIdx)];

        const std::size_t bvOffset = static_cast<std::size_t>(bv.get("byteOffset").asInt(0));
        const std::size_t accOffset = static_cast<std::size_t>(acc.get("byteOffset").asInt(0));
        const std::size_t count = static_cast<std::size_t>(acc.get("count").asInt(0));
        const int compType = acc.get("componentType").asInt(0);
        const std::size_t declaredStride = static_cast<std::size_t>(bv.get("byteStride").asInt(0));

        if (bvOffset + accOffset > binSize) return false;
        ptrOut = binPtr + bvOffset + accOffset;
        countOut = count;
        strideOut = declaredStride;
        compTypeOut = compType;
        return true;
    };

    const std::uint8_t* posPtr = nullptr;
    std::size_t posCount = 0, posStride = 0;
    int posComp = 0;
    if (!extractViewSlice(attrs.get("POSITION").asInt(-1), posPtr, posCount, posStride, posComp) || posComp != 5126) {
        return core::Result<MeshData>::failure("Invalid POSITION accessor in GLB");
    }
    if (posStride == 0) posStride = 12;
    if (static_cast<std::size_t>(posPtr - binPtr) + posCount * posStride > binSize) {
        return core::Result<MeshData>::failure("POSITION buffer out of bounds");
    }

    MeshData mesh{};
    mesh.name = meshObj.get("name").asStringOr("gltf_mesh");
    mesh.vertices.resize(posCount);
    for (std::size_t i = 0; i < posCount; ++i) {
        const std::uint8_t* p = posPtr + i * posStride;
        mesh.vertices[i].px = readF32LE(p);
        mesh.vertices[i].py = readF32LE(p + 4);
        mesh.vertices[i].pz = readF32LE(p + 8);
    }

    if (attrs.hasKey("NORMAL")) {
        const std::uint8_t* nrmPtr = nullptr;
        std::size_t nrmCount = 0, nrmStride = 0;
        int nrmComp = 0;
        if (extractViewSlice(attrs.get("NORMAL").asInt(-1), nrmPtr, nrmCount, nrmStride, nrmComp) &&
            nrmComp == 5126 && nrmCount == posCount) {
            if (nrmStride == 0) nrmStride = 12;
            if (static_cast<std::size_t>(nrmPtr - binPtr) + nrmCount * nrmStride <= binSize) {
                for (std::size_t i = 0; i < nrmCount; ++i) {
                    const std::uint8_t* n = nrmPtr + i * nrmStride;
                    mesh.vertices[i].nx = readF32LE(n);
                    mesh.vertices[i].ny = readF32LE(n + 4);
                    mesh.vertices[i].nz = readF32LE(n + 8);
                }
            }
        }
    }

    if (prim.hasKey("indices")) {
        const std::uint8_t* idxPtr = nullptr;
        std::size_t idxCount = 0, idxStride = 0;
        int idxComp = 0;
        if (!extractViewSlice(prim.get("indices").asInt(-1), idxPtr, idxCount, idxStride, idxComp)) {
            return core::Result<MeshData>::failure("Invalid indices accessor in GLB");
        }
        const std::size_t elemSize = (idxComp == 5123) ? 2 : (idxComp == 5125 ? 4 : 0);
        if (elemSize == 0 || static_cast<std::size_t>(idxPtr - binPtr) + idxCount * elemSize > binSize) {
            return core::Result<MeshData>::failure("Unsupported or out-of-bounds GLB index buffer");
        }
        mesh.indices.resize(idxCount);
        for (std::size_t i = 0; i < idxCount; ++i) {
            const std::uint32_t v = (elemSize == 2) ? readU16LE(idxPtr + i * 2) : readU32LE(idxPtr + i * 4);
            if (v >= posCount) {
                return core::Result<MeshData>::failure("GLB index references vertex out of range");
            }
            mesh.indices[i] = v;
        }
    } else {
        mesh.indices.resize(posCount);
        for (std::size_t i = 0; i < posCount; ++i) {
            mesh.indices[i] = static_cast<std::uint32_t>(i);
        }
    }

    return core::Result<MeshData>::success(std::move(mesh));
}

} // namespace nexus::render
