/*****************************************************************************
 *  mta_port/renderware — Implémentation IFP ANP3 & Skinning RpSkin/RpHAnim
 *  Licence : GNU GPLv3
 *****************************************************************************/
#include "mta_port/ifp_loader.hpp"
#include "mta_port/rw_path_util.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>

namespace mta_port::rw {

namespace {

uint32_t readU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8u) |
           (static_cast<uint32_t>(p[2]) << 16u) |
           (static_cast<uint32_t>(p[3]) << 24u);
}

int32_t readI32LE(const uint8_t* p) {
    return static_cast<int32_t>(readU32LE(p));
}

int16_t readI16LE(const uint8_t* p) {
    const uint16_t u = static_cast<uint16_t>(p[0]) |
                       static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8u);
    return static_cast<int16_t>(u);
}

using Mat4 = std::array<float, 16>;

Mat4 identityMat4() {
    return Mat4{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };
}

Mat4 mulMat4(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            r[col * 4 + row] =
                a[0 * 4 + row] * b[col * 4 + 0] +
                a[1 * 4 + row] * b[col * 4 + 1] +
                a[2 * 4 + row] * b[col * 4 + 2] +
                a[3 * 4 + row] * b[col * 4 + 3];
        }
    }
    return r;
}

Mat4 quatPosToMat4(float qx, float qy, float qz, float qw, float tx, float ty, float tz) {
    const float len = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
    if (len > 1e-6f) {
        qx /= len; qy /= len; qz /= len; qw /= len;
    } else {
        qx = qy = qz = 0.0f; qw = 1.0f;
    }
    const float xx = qx * qx, yy = qy * qy, zz = qz * qz;
    const float xy = qx * qy, xz = qx * qz, yz = qy * qz;
    const float wx = qw * qx, wy = qw * qy, wz = qw * qz;

    Mat4 m{};
    m[0]  = 1.0f - 2.0f * (yy + zz);
    m[1]  = 2.0f * (xy + wz);
    m[2]  = 2.0f * (xz - wy);
    m[3]  = 0.0f;

    m[4]  = 2.0f * (xy - wz);
    m[5]  = 1.0f - 2.0f * (xx + zz);
    m[6]  = 2.0f * (yz + wx);
    m[7]  = 0.0f;

    m[8]  = 2.0f * (xz + wy);
    m[9]  = 2.0f * (yz - wx);
    m[10] = 1.0f - 2.0f * (xx + yy);
    m[11] = 0.0f;

    m[12] = tx;
    m[13] = ty;
    m[14] = tz;
    m[15] = 1.0f;
    return m;
}

void slerpQuat(
    float ax, float ay, float az, float aw,
    float bx, float by, float bz, float bw,
    float t,
    float& ox, float& oy, float& oz, float& ow) {
    float dot = ax * bx + ay * by + az * bz + aw * bw;
    if (dot < 0.0f) {
        dot = -dot;
        bx = -bx; by = -by; bz = -bz; bw = -bw;
    }
    if (dot > 0.9995f) {
        ox = ax + t * (bx - ax);
        oy = ay + t * (by - ay);
        oz = az + t * (bz - az);
        ow = aw + t * (bw - aw);
    } else {
        const float theta0 = std::acos(std::clamp(dot, -1.0f, 1.0f));
        const float sinTheta0 = std::sin(theta0);
        const float theta = theta0 * t;
        const float s0 = std::sin(theta0 - theta) / sinTheta0;
        const float s1 = std::sin(theta) / sinTheta0;
        ox = s0 * ax + s1 * bx;
        oy = s0 * ay + s1 * by;
        oz = s0 * az + s1 * bz;
        ow = s0 * aw + s1 * bw;
    }
    const float len = std::sqrt(ox * ox + oy * oy + oz * oz + ow * ow);
    if (len > 1e-6f) {
        ox /= len; oy /= len; oz /= len; ow /= len;
    }
}

void sampleTrack(
    const IfpBoneTrack& track,
    float timeSec,
    float& qx, float& qy, float& qz, float& qw,
    bool& hasTrans,
    float& tx, float& ty, float& tz) {
    const auto& kfs = track.keyframes;
    if (kfs.empty()) {
        qx = qy = qz = 0.0f; qw = 1.0f;
        hasTrans = false;
        tx = ty = tz = 0.0f;
        return;
    }
    if (kfs.size() == 1u || timeSec <= kfs.front().timeSec) {
        const auto& k = kfs.front();
        qx = k.qx; qy = k.qy; qz = k.qz; qw = k.qw;
        hasTrans = k.hasTranslation;
        tx = k.tx; ty = k.ty; tz = k.tz;
        return;
    }
    if (timeSec >= kfs.back().timeSec) {
        const auto& k = kfs.back();
        qx = k.qx; qy = k.qy; qz = k.qz; qw = k.qw;
        hasTrans = k.hasTranslation;
        tx = k.tx; ty = k.ty; tz = k.tz;
        return;
    }

    // Recherche du segment [k0, k1]
    std::size_t idx = 0;
    while (idx + 1u < kfs.size() && kfs[idx + 1u].timeSec < timeSec) {
        ++idx;
    }
    const auto& k0 = kfs[idx];
    const auto& k1 = kfs[idx + 1u];
    const float span = std::max(1e-5f, k1.timeSec - k0.timeSec);
    const float alpha = std::clamp((timeSec - k0.timeSec) / span, 0.0f, 1.0f);

    slerpQuat(k0.qx, k0.qy, k0.qz, k0.qw, k1.qx, k1.qy, k1.qz, k1.qw, alpha, qx, qy, qz, qw);
    hasTrans = k0.hasTranslation && k1.hasTranslation;
    if (hasTrans) {
        tx = k0.tx + alpha * (k1.tx - k0.tx);
        ty = k0.ty + alpha * (k1.ty - k0.ty);
        tz = k0.tz + alpha * (k1.tz - k0.tz);
    } else {
        tx = ty = tz = 0.0f;
    }
}

}  // namespace

void IfpArchive::clear() {
    m_animations.clear();
}

bool IfpArchive::loadFile(const std::filesystem::path& ifpPath) {
    clear();
    std::ifstream ifs(ifpPath, std::ios::binary | std::ios::ate);
    if (!ifs) {
        return false;
    }
    const std::streamoff fileSize = ifs.tellg();
    if (fileSize < 36 || fileSize > 32 * 1024 * 1024) {
        return false;
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<std::size_t>(fileSize));
    ifs.read(reinterpret_cast<char*>(buf.data()), fileSize);
    if (!ifs) {
        return false;
    }
    return parseBytes(buf.data(), buf.size());
}

bool IfpArchive::parseBytes(const uint8_t* data, std::size_t size) {
    clear();
    if (!data || size < 36u || std::memcmp(data, "ANP3", 4) != 0) {
        return false;
    }

    const uint32_t numAnims = readU32LE(data + 32u);
    if (numAnims == 0 || numAnims > 4096u) {
        return false;
    }

    std::size_t pos = 36u;
    for (uint32_t a = 0; a < numAnims; ++a) {
        if (pos + 36u > size) {
            break;
        }
        char animNameBuf[25]{};
        std::memcpy(animNameBuf, data + pos, 24u);
        const uint32_t numObjs = readU32LE(data + pos + 24u);
        pos += 36u;

        IfpAnimation anim{};
        anim.name = animNameBuf;
        anim.nameLower = toLowerAscii(anim.name);

        if (numObjs > 256u) {
            break;
        }

        for (uint32_t o = 0; o < numObjs; ++o) {
            if (pos + 36u > size) {
                return !m_animations.empty();
            }
            const int32_t frameType = readI32LE(data + pos + 24u);
            const int32_t numFrames = readI32LE(data + pos + 28u);
            const int32_t boneId    = readI32LE(data + pos + 32u);
            pos += 36u;

            if (numFrames < 0 || numFrames > 65535) {
                return !m_animations.empty();
            }
            const std::size_t frameBytes = (frameType == 3) ? 10u : ((frameType == 4) ? 16u : 0u);
            if (frameBytes == 0u || pos + static_cast<std::size_t>(numFrames) * frameBytes > size) {
                return !m_animations.empty();
            }

            IfpBoneTrack track{};
            track.boneId = boneId;
            track.keyframes.reserve(static_cast<std::size_t>(numFrames));

            for (int32_t f = 0; f < numFrames; ++f) {
                const uint8_t* fp = data + pos + static_cast<std::size_t>(f) * frameBytes;
                IfpKeyframe kf{};
                kf.qx = static_cast<float>(readI16LE(fp + 0u)) / 4096.0f;
                kf.qy = static_cast<float>(readI16LE(fp + 2u)) / 4096.0f;
                kf.qz = static_cast<float>(readI16LE(fp + 4u)) / 4096.0f;
                kf.qw = static_cast<float>(readI16LE(fp + 6u)) / 4096.0f;
                kf.timeSec = static_cast<float>(readI16LE(fp + 8u)) / 60.0f;
                if (frameType == 4) {
                    kf.hasTranslation = true;
                    kf.tx = static_cast<float>(readI16LE(fp + 10u)) / 1024.0f;
                    kf.ty = static_cast<float>(readI16LE(fp + 12u)) / 1024.0f;
                    kf.tz = static_cast<float>(readI16LE(fp + 14u)) / 1024.0f;
                }
                if (kf.timeSec > anim.durationSec) {
                    anim.durationSec = kf.timeSec;
                }
                track.keyframes.push_back(kf);
            }
            pos += static_cast<std::size_t>(numFrames) * frameBytes;

            if (boneId >= 0 && !track.keyframes.empty()) {
                anim.tracksByBoneId.emplace(boneId, std::move(track));
            }
        }

        if (!anim.nameLower.empty() && !anim.tracksByBoneId.empty()) {
            m_animations.emplace(anim.nameLower, std::move(anim));
        }
    }

    return !m_animations.empty();
}

const IfpAnimation* IfpArchive::findAnimation(const std::string& nameLower) const {
    const auto it = m_animations.find(toLowerAscii(nameLower));
    return it != m_animations.end() ? &it->second : nullptr;
}

bool evaluateSkinnedMesh(
    const RwMesh& baseMesh,
    const IfpAnimation* clip,
    float timeSec,
    bool stripHorizontalRootMotion,
    std::vector<RwVertex>& outVertices,
    bool loop,
    bool stripVerticalRootMotion) {
    if (!baseMesh.isSkinned()) {
        return false;
    }

    const auto& skin = baseMesh.skin;
    const std::size_t frameCount = skin.frames.size();
    const std::size_t boneCount = skin.invBindMatrices.size();

    float evalTime = 0.0f;
    if (clip && clip->durationSec > 1e-4f) {
        const float clamped = std::max(0.0f, timeSec);
        evalTime = loop ? std::fmod(clamped, clip->durationSec)
                        : std::min(clamped, clip->durationSec);
    }

    std::vector<Mat4> localMats(frameCount);
    for (std::size_t k = 0; k < frameCount; ++k) {
        localMats[k] = skin.frames[k].restLocal;
        const int32_t bid = skin.frames[k].boneId;
        if (clip && bid >= 0) {
            const auto it = clip->tracksByBoneId.find(bid);
            if (it != clip->tracksByBoneId.end()) {
                float qx = 0.0f, qy = 0.0f, qz = 0.0f, qw = 1.0f;
                bool hasT = false;
                float tx = 0.0f, ty = 0.0f, tz = 0.0f;
                sampleTrack(it->second, evalTime, qx, qy, qz, qw, hasT, tx, ty, tz);

                float px = skin.frames[k].restLocal[12];
                float py = skin.frames[k].restLocal[13];
                float pz = skin.frames[k].restLocal[14];
                if (hasT) {
                    if (stripHorizontalRootMotion && bid == 0) {
                        if (!stripVerticalRootMotion) {
                            pz += tz;
                        }
                    } else {
                        px += tx;
                        py += ty;
                        pz += tz;
                    }
                }
                localMats[k] = quatPosToMat4(qx, qy, qz, qw, px, py, pz);
            }
        }
    }

    // Cinématique directe (chaîne de frames parents)
    std::vector<Mat4> worldMats(frameCount);
    for (std::size_t k = 0; k < frameCount; ++k) {
        Mat4 acc = localMats[k];
        int32_t par = skin.frames[k].parent;
        int guard = 0;
        while (par >= 0 && static_cast<std::size_t>(par) < frameCount && guard++ < 64) {
            acc = mulMat4(localMats[static_cast<std::size_t>(par)], acc);
            par = skin.frames[static_cast<std::size_t>(par)].parent;
        }
        worldMats[k] = acc;
    }

    // Matrices finales de skinning = worldMat[frame(bone)] * invBind[bone]
    // Si aucun clip IFP n'est disponible, redresse la pose de repos (Y-up -> Z-up)
    const Mat4 restStandFix = clip
        ? identityMat4()
        : quatPosToMat4(0.70710678f, 0.0f, 0.0f, 0.70710678f, 0.0f, 0.0f, 0.0f);

    std::vector<Mat4> skinMats(boneCount, identityMat4());
    for (std::size_t b = 0; b < boneCount; ++b) {
        const int32_t fk = (b < skin.boneIdxToFrame.size()) ? skin.boneIdxToFrame[b] : 0;
        const Mat4& wm = (fk >= 0 && static_cast<std::size_t>(fk) < frameCount)
            ? worldMats[static_cast<std::size_t>(fk)]
            : worldMats[0];
        const Mat4 combined = mulMat4(wm, skin.invBindMatrices[b]);
        skinMats[b] = clip ? combined : mulMat4(restStandFix, combined);
    }

    const std::size_t vc = baseMesh.vertices.size();
    outVertices.resize(vc);

    for (std::size_t i = 0; i < vc; ++i) {
        const RwVertex& src = baseMesh.vertices[i];
        const auto& bIdx = skin.vertexBoneIndices[i];
        const auto& bW = skin.vertexBoneWeights[i];

        float wSum = bW[0] + bW[1] + bW[2] + bW[3];
        RwVertex dst = src;

        if (wSum < 1e-4f) {
            const Mat4& m = skinMats[0];
            dst.px = m[0] * src.px + m[4] * src.py + m[8]  * src.pz + m[12];
            dst.py = m[1] * src.px + m[5] * src.py + m[9]  * src.pz + m[13];
            dst.pz = m[2] * src.px + m[6] * src.py + m[10] * src.pz + m[14];
            dst.nx = m[0] * src.nx + m[4] * src.ny + m[8]  * src.nz;
            dst.ny = m[1] * src.nx + m[5] * src.ny + m[9]  * src.nz;
            dst.nz = m[2] * src.nx + m[6] * src.ny + m[10] * src.nz;
        } else {
            const float invW = 1.0f / wSum;
            float px = 0.0f, py = 0.0f, pz = 0.0f;
            float nx = 0.0f, ny = 0.0f, nz = 0.0f;
            for (int k = 0; k < 4; ++k) {
                const float w = bW[k] * invW;
                if (w <= 1e-5f) continue;
                const std::size_t bi = bIdx[k];
                if (bi >= boneCount) continue;
                const Mat4& m = skinMats[bi];
                px += w * (m[0] * src.px + m[4] * src.py + m[8]  * src.pz + m[12]);
                py += w * (m[1] * src.px + m[5] * src.py + m[9]  * src.pz + m[13]);
                pz += w * (m[2] * src.px + m[6] * src.py + m[10] * src.pz + m[14]);
                nx += w * (m[0] * src.nx + m[4] * src.ny + m[8]  * src.nz);
                ny += w * (m[1] * src.nx + m[5] * src.ny + m[9]  * src.nz);
                nz += w * (m[2] * src.nx + m[6] * src.ny + m[10] * src.nz);
            }
            const float nLen = std::sqrt(nx * nx + ny * ny + nz * nz);
            if (nLen > 1e-5f) {
                nx /= nLen; ny /= nLen; nz /= nLen;
            } else {
                nx = 0.0f; ny = 0.0f; nz = 1.0f;
            }
            dst.px = px; dst.py = py; dst.pz = pz;
            dst.nx = nx; dst.ny = ny; dst.nz = nz;
        }
        outVertices[i] = dst;
    }

    return true;
}

}  // namespace mta_port::rw
