#pragma once

#include "nexus/core/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace nexus::render {

struct VertexPN {
    float px{0.0f}, py{0.0f}, pz{0.0f};
    float nx{0.0f}, ny{1.0f}, nz{0.0f};
};

struct MeshData {
    std::string name{};
    std::vector<VertexPN> vertices{};
    std::vector<std::uint32_t> indices{};
};

/**
 * Lightweight, zero-external-dependency glTF 2.0 Binary (.glb) loader.
 * Enables any NexusMP server to distribute 100% open-standard 3D vehicles, props,
 * buildings, and character meshes without proprietary formats.
 */
class GltfLoader {
public:
    static core::Result<MeshData> loadGlbFromMemory(const std::uint8_t* data, std::size_t size);
    static core::Result<MeshData> loadGlbFromFile(const std::string& filePath);
};

} // namespace nexus::render
