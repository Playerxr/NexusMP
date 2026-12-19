/*****************************************************************************
 *  mta_port/renderware — Chargeur open-source IFP (ANP3 GTA:SA) & Skinning
 *  Lit les véritables animations de personnages (IDLE_stance, WALK_player,
 *  run_player, sprint_civi, JUMP_glide, etc.) depuis anim/ped.ifp fourni par
 *  l'utilisateur et évalue la pose squelettique RpHAnim + RpSkin.
 *  Licence : GNU GPLv3
 *****************************************************************************/
#pragma once

#include "mta_port/rw_types.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace mta_port::rw {

struct IfpKeyframe {
    float timeSec{0.0f};
    float qx{0.0f}, qy{0.0f}, qz{0.0f}, qw{1.0f};
    float tx{0.0f}, ty{0.0f}, tz{0.0f};
    bool hasTranslation{false};
};

struct IfpBoneTrack {
    int32_t boneId{-1};
    std::vector<IfpKeyframe> keyframes;
};

struct IfpAnimation {
    std::string name;
    std::string nameLower;
    float durationSec{0.0f};
    std::unordered_map<int32_t, IfpBoneTrack> tracksByBoneId;
};

class IfpArchive {
public:
    IfpArchive() = default;
    ~IfpArchive() = default;

    void clear();

    bool loadFile(const std::filesystem::path& ifpPath);
    bool parseBytes(const uint8_t* data, std::size_t size);

    const IfpAnimation* findAnimation(const std::string& nameLower) const;
    std::size_t animationCount() const noexcept { return m_animations.size(); }

private:
    std::unordered_map<std::string, IfpAnimation> m_animations;
};

// Évalue la pose squelettique complète (RpHAnim + RpSkin + ANP3 IFP) sur outVertices.
// Si clip == nullptr, applique la pose de repos debout orientée San Andreas Z-up.
bool evaluateSkinnedMesh(
    const RwMesh& baseMesh,
    const IfpAnimation* clip,
    float timeSec,
    bool stripHorizontalRootMotion,
    std::vector<RwVertex>& outVertices,
    bool loop = true,
    bool stripVerticalRootMotion = false);

}  // namespace mta_port::rw
