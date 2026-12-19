/*****************************************************************************
 *  libmta_android_core.so — Implémentation du moteur OpenGL ES 3.0 RenderWare
 *  Licence : GNU GPLv3
 *****************************************************************************/
#include "rw_gles_world_renderer.hpp"

#include <android/log.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <sstream>

#define RW_GL_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "MTA-RW-GLES3", __VA_ARGS__)
#define RW_GL_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "MTA-RW-GLES3", __VA_ARGS__)

namespace mta_port::android_gl {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr std::size_t kMaxGpuMeshes = 768u;
constexpr std::size_t kMaxGpuTextures = 1024u;

const char* kVertShaderSrc = R"(#version 300 es
precision highp float;

layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNorm;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec4 aColor;

uniform mat4 uMvp;
uniform mat4 uModel;

out vec2 vUv;
out vec3 vWorldPos;
out vec3 vWorldNorm;
out vec4 vColor;

void main() {
    vec4 worldPos = uModel * vec4(aPos, 1.0);
    vWorldPos = worldPos.xyz;
    vWorldNorm = normalize(mat3(uModel) * aNorm);
    vUv = aUv;
    vColor = aColor;
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)";

const char* kFragShaderSrc = R"(#version 300 es
precision mediump float;

in vec2 vUv;
in vec3 vWorldPos;
in vec3 vWorldNorm;
in vec4 vColor;

uniform sampler2D uTex;
uniform vec4 uDiffuse;
uniform vec3 uCamPos;
uniform float uAlphaTest;

out vec4 fragColor;

void main() {
    vec4 texSample = texture(uTex, vUv);
    float alpha = texSample.a * uDiffuse.a;
    if (uAlphaTest > 0.0 && alpha < uAlphaTest) {
        discard;
    }

    // Lumière solaire douce + couleur pré-éclairée RenderWare (jour)
    vec3 sunDir = normalize(vec3(0.45, -0.35, 0.82));
    float ndl = max(dot(normalize(vWorldNorm), sunDir), 0.0);
    float light = 0.62 + 0.38 * ndl;

    vec3 prelit = mix(vec3(1.0), vColor.rgb, 0.45);
    vec3 baseRgb = texSample.rgb * uDiffuse.rgb * prelit * light;

    // Brouillard atmosphérique chaud façon Los Santos
    float dist = length(vWorldPos - uCamPos);
    float fogFactor = clamp((dist - 135.0) / 230.0, 0.0, 0.86);
    vec3 skyFog = vec3(0.56, 0.73, 0.90);
    vec3 finalRgb = mix(baseRgb, skyFog, fogFactor);

    fragColor = vec4(finalRgb, uAlphaTest > 0.0 ? alpha : 1.0);
}
)";

GLuint compileShader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    if (!s) return 0;
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char logBuf[512]{};
        glGetShaderInfoLog(s, sizeof(logBuf), nullptr, logBuf);
        RW_GL_LOGE("Shader compile error: %s", logBuf);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

using Mat4 = std::array<float, 16>;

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

Mat4 perspectiveMat4(float fovYDeg, float aspect, float zNear, float zFar) {
    const float f = 1.0f / std::tan(fovYDeg * kDegToRad * 0.5f);
    Mat4 m{};
    m[0] = f / std::max(0.1f, aspect);
    m[5] = f;
    m[10] = (zFar + zNear) / (zNear - zFar);
    m[11] = -1.0f;
    m[14] = (2.0f * zFar * zNear) / (zNear - zFar);
    return m;
}

Mat4 lookAtZUp(
    float ex, float ey, float ez,
    float tx, float ty, float tz) {
    float fx = tx - ex, fy = ty - ey, fz = tz - ez;
    const float fl = std::sqrt(fx * fx + fy * fy + fz * fz);
    if (fl > 1e-5f) { fx /= fl; fy /= fl; fz /= fl; }

    // up = (0, 0, 1) dans le repère San Andreas Z-up
    float sx = fy * 1.0f - fz * 0.0f;
    float sy = fz * 0.0f - fx * 1.0f;
    float sz = fx * 0.0f - fy * 0.0f;
    const float sl = std::sqrt(sx * sx + sy * sy + sz * sz);
    if (sl > 1e-5f) { sx /= sl; sy /= sl; sz /= sl; }

    const float ux = sy * fz - sz * fy;
    const float uy = sz * fx - sx * fz;
    const float uz = sx * fy - sy * fx;

    Mat4 m{};
    m[0] = sx;  m[4] = sy;  m[8]  = sz;  m[12] = -(sx * ex + sy * ey + sz * ez);
    m[1] = ux;  m[5] = uy;  m[9]  = uz;  m[13] = -(ux * ex + uy * ey + uz * ez);
    m[2] = -fx; m[6] = -fy; m[10] = -fz; m[14] =  (fx * ex + fy * ey + fz * ez);
    m[3] = 0.0f; m[7] = 0.0f; m[11] = 0.0f; m[15] = 1.0f;
    return m;
}

// Construit la matrice modèle 4x4 depuis un placement IPL GTA:SA.
// Dans les IPL GTA:SA, le quaternion stocké est conjugué (-qx, -qy, -qz, qw).
Mat4 buildInstanceModelMatrix(const mta_port::rw::RwMapInstance& inst) {
    float qx = -inst.rotX;
    float qy = -inst.rotY;
    float qz = -inst.rotZ;
    float qw = inst.rotW;
    const float qlen = std::sqrt(qx * qx + qy * qy + qz * qz + qw * qw);
    if (qlen > 1e-5f) {
        qx /= qlen; qy /= qlen; qz /= qlen; qw /= qlen;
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

    m[12] = inst.posX;
    m[13] = inst.posY;
    m[14] = inst.posZ;
    m[15] = 1.0f;
    return m;
}

// Matrice modèle 4x4 en rotation Euler ZXY (RZ(z) * RX(x) * RY(y)), conforme à MTA/GTA:SA
Mat4 buildEulerModelMatrix(float x, float y, float z, float rxDeg, float ryDeg, float rzDeg) {
    const float rx = rxDeg * kDegToRad;
    const float ry = ryDeg * kDegToRad;
    const float rz = rzDeg * kDegToRad;
    const float cx = std::cos(rx), sx = std::sin(rx);
    const float cy = std::cos(ry), sy = std::sin(ry);
    const float cz = std::cos(rz), sz = std::sin(rz);

    Mat4 m{};
    m[0]  = cy * cz - sx * sy * sz;
    m[1]  = cy * sz + sx * sy * cz;
    m[2]  = -cx * sy;
    m[3]  = 0.0f;

    m[4]  = -cx * sz;
    m[5]  = cx * cz;
    m[6]  = sx;
    m[7]  = 0.0f;

    m[8]  = sx * cy * sz + sy * cz;
    m[9]  = sy * sz - sx * cy * cz;
    m[10] = cx * cy;
    m[11] = 0.0f;

    m[12] = x;
    m[13] = y;
    m[14] = z;
    m[15] = 1.0f;
    return m;
}

double nowSeconds() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
}

struct FrustumPlanes {
    float p[6][4]{};  // a, b, c, d normalisés (point inside si a*x + b*y + c*z + d >= -r)
};

FrustumPlanes extractFrustumPlanes(const Mat4& vp) {
    FrustumPlanes fp{};
    auto setPlane = [&](int idx, float a, float b, float c, float d) {
        const float invLen = 1.0f / std::max(1e-6f, std::sqrt(a * a + b * b + c * c));
        fp.p[idx][0] = a * invLen;
        fp.p[idx][1] = b * invLen;
        fp.p[idx][2] = c * invLen;
        fp.p[idx][3] = d * invLen;
    };
    // Colonnes vp[col*4 + row] -> ligne r = (vp[r], vp[4+r], vp[8+r], vp[12+r])
    setPlane(0, vp[3] + vp[0], vp[7] + vp[4], vp[11] + vp[8],  vp[15] + vp[12]);  // Left
    setPlane(1, vp[3] - vp[0], vp[7] - vp[4], vp[11] - vp[8],  vp[15] - vp[12]);  // Right
    setPlane(2, vp[3] + vp[1], vp[7] + vp[5], vp[11] + vp[9],  vp[15] + vp[13]);  // Bottom
    setPlane(3, vp[3] - vp[1], vp[7] - vp[5], vp[11] - vp[9],  vp[15] - vp[13]);  // Top
    setPlane(4, vp[3] + vp[2], vp[7] + vp[6], vp[11] + vp[10], vp[15] + vp[14]);  // Near
    setPlane(5, vp[3] - vp[2], vp[7] - vp[6], vp[11] - vp[10], vp[15] - vp[14]);  // Far
    return fp;
}

bool sphereInFrustum(const FrustumPlanes& fp, float x, float y, float z, float radius) {
    for (int i = 0; i < 6; ++i) {
        const float dist = fp.p[i][0] * x + fp.p[i][1] * y + fp.p[i][2] * z + fp.p[i][3];
        if (dist < -radius) {
            return false;
        }
    }
    return true;
}

}  // namespace

RwGlesWorldRenderer::~RwGlesWorldRenderer() {
    unmount();
}

bool RwGlesWorldRenderer::mountUserDataDir(const std::string& userDir) {
    const bool ok = m_streamer.mountUserDataDir(userDir);
    std::lock_guard<std::mutex> lock(m_stateMutex);
    m_forceRequery = true;
    m_pendingGlReset = true;
    m_visibleInstances.clear();
    RW_GL_LOGI("mountUserDataDir('%s') -> %s | %s",
               userDir.c_str(), ok ? "OK" : "FAIL", m_streamer.buildStatsJson().c_str());
    return ok;
}

void RwGlesWorldRenderer::unmount() {
    m_streamer.unmount();
    std::lock_guard<std::mutex> lock(m_stateMutex);
    m_visibleInstances.clear();
    m_forceRequery = true;
    m_pendingGlReset = true;
}

bool RwGlesWorldRenderer::initShaders() {
    if (m_program) {
        glDeleteProgram(m_program);
        m_program = 0;
    }
    GLuint vs = compileShader(GL_VERTEX_SHADER, kVertShaderSrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, kFragShaderSrc);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }

    m_program = glCreateProgram();
    glAttachShader(m_program, vs);
    glAttachShader(m_program, fs);
    glLinkProgram(m_program);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = 0;
    glGetProgramiv(m_program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char logBuf[512]{};
        glGetProgramInfoLog(m_program, sizeof(logBuf), nullptr, logBuf);
        RW_GL_LOGE("Program link error: %s", logBuf);
        glDeleteProgram(m_program);
        m_program = 0;
        return false;
    }

    m_uMvpLoc = glGetUniformLocation(m_program, "uMvp");
    m_uModelLoc = glGetUniformLocation(m_program, "uModel");
    m_uDiffuseLoc = glGetUniformLocation(m_program, "uDiffuse");
    m_uTexLoc = glGetUniformLocation(m_program, "uTex");
    m_uCamPosLoc = glGetUniformLocation(m_program, "uCamPos");
    m_uAlphaTestLoc = glGetUniformLocation(m_program, "uAlphaTest");
    return true;
}

void RwGlesWorldRenderer::ensureFallbackWhiteTexture() {
    if (m_whiteTex != 0) return;
    glGenTextures(1, &m_whiteTex);
    glBindTexture(GL_TEXTURE_2D, m_whiteTex);
    const uint8_t white[4] = {220, 224, 230, 255};
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
}

void RwGlesWorldRenderer::releaseGlResources() {
    for (auto& [k, gm] : m_gpuMeshes) {
        if (gm.vbo) glDeleteBuffers(1, &gm.vbo);
        for (auto& sm : gm.subMeshes) {
            if (sm.ibo) glDeleteBuffers(1, &sm.ibo);
        }
    }
    m_gpuMeshes.clear();

    for (auto& [k, gt] : m_gpuTextures) {
        if (gt.id && gt.id != m_whiteTex) {
            glDeleteTextures(1, &gt.id);
        }
    }
    m_gpuTextures.clear();

    if (m_whiteTex) {
        glDeleteTextures(1, &m_whiteTex);
        m_whiteTex = 0;
    }
    if (m_playerSkinnedVbo) {
        glDeleteBuffers(1, &m_playerSkinnedVbo);
        m_playerSkinnedVbo = 0;
        m_playerSkinnedVboCap = 0;
    }
    if (m_program) {
        glDeleteProgram(m_program);
        m_program = 0;
    }
    m_glInitialized = false;
}

void RwGlesWorldRenderer::onSurfaceCreated() {
    // Un nouveau contexte EGL invalide tous les anciens IDs OpenGL
    m_gpuMeshes.clear();
    m_gpuTextures.clear();
    m_whiteTex = 0;
    m_playerSkinnedVbo = 0;
    m_playerSkinnedVboCap = 0;
    m_program = 0;

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_CULL_FACE);  // Certains murs/clôtures GTA:SA sont simple-face inversés
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    m_glInitialized = initShaders();
    ensureFallbackWhiteTexture();
    m_lastFrameTimeSec = nowSeconds();
    RW_GL_LOGI("OpenGL ES 3.0 surface initialized (shaders=%s)", m_glInitialized ? "OK" : "FAIL");
}

void RwGlesWorldRenderer::onSurfaceChanged(int width, int height) {
    m_viewportW = std::max(1, width);
    m_viewportH = std::max(1, height);
    glViewport(0, 0, m_viewportW, m_viewportH);
}

void RwGlesWorldRenderer::setMoveInput(float strafeX, float forwardY, float verticalZ) {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    m_moveStrafe = std::clamp(strafeX, -1.0f, 1.0f);
    m_moveForward = std::clamp(forwardY, -1.0f, 1.0f);
    m_moveVertical = std::clamp(verticalZ, -1.0f, 1.0f);
}

void RwGlesWorldRenderer::addLookDelta(float deltaYawDeg, float deltaPitchDeg) {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    m_yawDeg += deltaYawDeg;
    if (m_yawDeg > 360.0f) m_yawDeg -= 360.0f;
    if (m_yawDeg < -360.0f) m_yawDeg += 360.0f;
    if (m_thirdPersonMode) {
        m_pitchDeg = std::clamp(m_pitchDeg + deltaPitchDeg, -32.0f, 16.0f);
    } else {
        m_pitchDeg = std::clamp(m_pitchDeg + deltaPitchDeg, -80.0f, 80.0f);
    }
}

void RwGlesWorldRenderer::teleportTo(float x, float y, float z, float yawDeg) {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    m_playerX = x;
    m_playerY = y;
    m_playerZ = z;
    m_playerVelZ = 0.0f;
    m_playerHeadingDeg = yawDeg;
    m_isGrounded = false;
    m_needsGroundSnap = true;
    m_jumpBufferSec = 0.0f;
    m_coyoteTimerSec = 0.0f;
    m_airTimeSec = 0.0f;
    m_landAnimTimerSec = 0.0f;
    m_lastSafeX = x;
    m_lastSafeY = y;
    m_lastSafeZ = z;
    m_hasLastSafe = false;
    m_camSpringDist = 3.85f;
    m_camPivotZ = z + 1.50f;
    m_camSpringBlocked = false;
    m_camX = x;
    m_camY = y;
    m_camZ = z + 2.5f;
    m_yawDeg = yawDeg;
    m_pitchDeg = m_thirdPersonMode ? -12.0f : -8.0f;
    m_forceRequery = true;
    ++m_teleportEpoch;
}

void RwGlesWorldRenderer::setControlMode(bool thirdPerson) {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    if (m_thirdPersonMode == thirdPerson) return;
    m_thirdPersonMode = thirdPerson;
    if (thirdPerson) {
        // Repose le personnage juste sous la caméra libre actuelle
        m_playerX = m_camX;
        m_playerY = m_camY;
        m_playerZ = m_camZ;
        m_playerVelZ = 0.0f;
        m_playerHeadingDeg = m_yawDeg;
        m_needsGroundSnap = true;
        m_camSpringDist = 3.85f;
        m_camPivotZ = m_camZ + 1.50f;
        m_camSpringBlocked = false;
        m_pitchDeg = std::clamp(m_pitchDeg, -32.0f, 16.0f);
    }
    m_forceRequery = true;
}

void RwGlesWorldRenderer::setSprinting(bool sprinting) {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    m_isSprinting = sprinting;
}

void RwGlesWorldRenderer::triggerJump() {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    // Buffer d'entrée 160 ms : évite qu'un appui juste avant l'atterrissage soit ignoré
    m_jumpBufferSec = 0.16f;
}

void RwGlesWorldRenderer::setPlayerSkin(const std::string& skinNameLower) {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    if (!skinNameLower.empty()) {
        m_playerSkinLower = skinNameLower;
    }
}

void RwGlesWorldRenderer::getCameraPosition(float& outX, float& outY, float& outZ) const {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    if (m_thirdPersonMode) {
        outX = m_playerX;
        outY = m_playerY;
        outZ = m_playerZ + 1.0f;
    } else {
        outX = m_camX;
        outY = m_camY;
        outZ = m_camZ;
    }
}

void RwGlesWorldRenderer::getCameraState(
    float& outX, float& outY, float& outZ, float& outYawDeg, float& outPitchDeg) const {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    outX = m_camX;
    outY = m_camY;
    outZ = m_camZ;
    outYawDeg = m_yawDeg;
    outPitchDeg = m_pitchDeg;
}

void RwGlesWorldRenderer::getPlayerWorldState(
    float& outX, float& outY, float& outZ, float& outHeadingDeg, float& outPitchDeg) const {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    if (m_thirdPersonMode) {
        outX = m_playerX;
        outY = m_playerY;
        outZ = m_playerZ + 0.96f;
        outHeadingDeg = m_playerHeadingDeg;
        outPitchDeg = m_pitchDeg;
    } else {
        outX = m_camX;
        outY = m_camY;
        outZ = m_camZ;
        outHeadingDeg = m_yawDeg;
        outPitchDeg = m_pitchDeg;
    }
}

void RwGlesWorldRenderer::setDynamicEntities(std::vector<DynamicRenderEntity> entities) {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    m_dynamicEntities = std::move(entities);
}

void RwGlesWorldRenderer::refreshVisibleInstancesIfNeeded() {
    float cx = 0.0f, cy = 0.0f, cz = 0.0f;
    bool needQuery = false;
    {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        cx = m_thirdPersonMode ? m_playerX : m_camX;
        cy = m_thirdPersonMode ? m_playerY : m_camY;
        cz = m_thirdPersonMode ? m_playerZ : m_camZ;
        const float dx = cx - m_lastQueryX;
        const float dy = cy - m_lastQueryY;
        const float dz = cz - m_lastQueryZ;
        needQuery = m_forceRequery || (dx * dx + dy * dy + dz * dz > 64.0f);
    }
    if (!needQuery || !m_streamer.isMounted()) {
        return;
    }

    const auto ptrs = m_streamer.queryNearbyInstances(cx, cy, cz, 220.0f, 340u);
    std::vector<mta_port::rw::RwMapInstance> copies;
    copies.reserve(ptrs.size());
    for (const auto* p : ptrs) {
        if (p) copies.push_back(*p);
    }

    std::lock_guard<std::mutex> lock(m_stateMutex);
    m_visibleInstances = std::move(copies);
    m_lastQueryX = cx;
    m_lastQueryY = cy;
    m_lastQueryZ = cz;
    m_forceRequery = false;
}

RwGlesWorldRenderer::GpuMesh* RwGlesWorldRenderer::getOrUploadGpuMesh(
    const std::string& modelNameLower,
    int& uploadBudget) {
    const auto it = m_gpuMeshes.find(modelNameLower);
    if (it != m_gpuMeshes.end()) {
        it->second.lastUsedFrame = m_frameCounter;
        return it->second.valid ? &it->second : nullptr;
    }
    if (uploadBudget <= 0) {
        return nullptr;
    }
    --uploadBudget;

    // Éviction LRU douce (~15% des plus anciens) au lieu d'une purge totale du cache GPU
    if (m_gpuMeshes.size() >= kMaxGpuMeshes) {
        std::vector<std::pair<uint64_t, std::string>> lru;
        lru.reserve(m_gpuMeshes.size());
        for (const auto& [k, gm] : m_gpuMeshes) {
            lru.emplace_back(gm.lastUsedFrame, k);
        }
        const std::size_t toEvict = std::max<std::size_t>(16u, m_gpuMeshes.size() / 6u);
        std::nth_element(lru.begin(), lru.begin() + static_cast<std::ptrdiff_t>(toEvict), lru.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
        for (std::size_t i = 0; i < toEvict; ++i) {
            auto eit = m_gpuMeshes.find(lru[i].second);
            if (eit != m_gpuMeshes.end()) {
                if (eit->second.vbo) glDeleteBuffers(1, &eit->second.vbo);
                for (auto& sm : eit->second.subMeshes) {
                    if (sm.ibo) glDeleteBuffers(1, &sm.ibo);
                }
                m_gpuMeshes.erase(eit);
            }
        }
    }

    auto cpuMesh = m_streamer.loadModelMesh(modelNameLower);
    GpuMesh gm{};
    gm.lastUsedFrame = m_frameCounter;
    if (!cpuMesh || cpuMesh->vertices.empty() || cpuMesh->subMeshes.empty()) {
        m_gpuMeshes[modelNameLower] = std::move(gm);
        return nullptr;
    }
    gm.boundCenter[0] = cpuMesh->boundCenter[0];
    gm.boundCenter[1] = cpuMesh->boundCenter[1];
    gm.boundCenter[2] = cpuMesh->boundCenter[2];
    gm.boundRadius = cpuMesh->boundRadius;

    // Si maillage skinné (personnage), pré-évalue la pose debout IDLE_stance pour le VBO statique
    // (permet aux joueurs distants MTA de se tenir debout naturellement)
    std::vector<mta_port::rw::RwVertex> skinnedStatic;
    const mta_port::rw::RwVertex* vboSrc = cpuMesh->vertices.data();
    std::size_t vboCount = cpuMesh->vertices.size();
    if (cpuMesh->isSkinned()) {
        const auto* idleClip = m_streamer.pedAnimations().findAnimation("idle_stance");
        if (mta_port::rw::evaluateSkinnedMesh(*cpuMesh, idleClip, 0.0f, true, skinnedStatic) &&
            skinnedStatic.size() == cpuMesh->vertices.size()) {
            vboSrc = skinnedStatic.data();
        }
    }

    glGenBuffers(1, &gm.vbo);
    glBindBuffer(GL_ARRAY_BUFFER, gm.vbo);
    glBufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(vboCount * sizeof(mta_port::rw::RwVertex)),
        vboSrc,
        GL_STATIC_DRAW);

    for (const auto& sm : cpuMesh->subMeshes) {
        if (sm.indices.empty()) continue;
        GpuSubMesh gsm{};
        gsm.indexCount = static_cast<GLsizei>(sm.indices.size());
        gsm.textureNameLower = sm.textureNameLower;
        for (int c = 0; c < 4; ++c) {
            gsm.diffuse[c] = static_cast<float>(sm.diffuse[c]) / 255.0f;
        }
        glGenBuffers(1, &gsm.ibo);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gsm.ibo);
        glBufferData(
            GL_ELEMENT_ARRAY_BUFFER,
            static_cast<GLsizeiptr>(sm.indices.size() * sizeof(uint32_t)),
            sm.indices.data(),
            GL_STATIC_DRAW);
        gm.subMeshes.push_back(std::move(gsm));
    }

    gm.valid = (gm.vbo != 0 && !gm.subMeshes.empty());
    const auto inserted = m_gpuMeshes.emplace(modelNameLower, std::move(gm));
    return inserted.first->second.valid ? &inserted.first->second : nullptr;
}

RwGlesWorldRenderer::GpuTexture RwGlesWorldRenderer::getOrUploadGpuTexture(
    const std::string& texNameLower,
    const std::string& txdHintLower,
    int& texBudget) {
    if (texNameLower.empty()) {
        return GpuTexture{m_whiteTex, m_frameCounter, false};
    }
    const auto it = m_gpuTextures.find(texNameLower);
    if (it != m_gpuTextures.end()) {
        it->second.lastUsedFrame = m_frameCounter;
        return it->second.id ? it->second : GpuTexture{m_whiteTex, m_frameCounter, false};
    }
    if (texBudget <= 0) {
        return GpuTexture{m_whiteTex, m_frameCounter, false};
    }
    --texBudget;

    // Éviction LRU douce des textures (~15% des plus anciennes)
    if (m_gpuTextures.size() >= kMaxGpuTextures) {
        std::vector<std::pair<uint64_t, std::string>> lru;
        lru.reserve(m_gpuTextures.size());
        for (const auto& [k, gt] : m_gpuTextures) {
            lru.emplace_back(gt.lastUsedFrame, k);
        }
        const std::size_t toEvict = std::max<std::size_t>(24u, m_gpuTextures.size() / 6u);
        std::nth_element(lru.begin(), lru.begin() + static_cast<std::ptrdiff_t>(toEvict), lru.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
        for (std::size_t i = 0; i < toEvict; ++i) {
            auto eit = m_gpuTextures.find(lru[i].second);
            if (eit != m_gpuTextures.end()) {
                if (eit->second.id && eit->second.id != m_whiteTex) {
                    glDeleteTextures(1, &eit->second.id);
                }
                m_gpuTextures.erase(eit);
            }
        }
    }

    auto cpuTex = m_streamer.loadTextureRgba(texNameLower, txdHintLower);
    if (!cpuTex || cpuTex->rgba.empty() || cpuTex->width == 0 || cpuTex->height == 0) {
        m_gpuTextures[texNameLower] = GpuTexture{0, m_frameCounter, false};
        return GpuTexture{m_whiteTex, m_frameCounter, false};
    }

    GLuint tid = 0;
    glGenTextures(1, &tid);
    glBindTexture(GL_TEXTURE_2D, tid);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexImage2D(
        GL_TEXTURE_2D, 0, GL_RGBA,
        static_cast<GLsizei>(cpuTex->width),
        static_cast<GLsizei>(cpuTex->height),
        0, GL_RGBA, GL_UNSIGNED_BYTE,
        cpuTex->rgba.data());
    glGenerateMipmap(GL_TEXTURE_2D);

    const GpuTexture entry{tid, m_frameCounter, cpuTex->hasAlpha};
    m_gpuTextures[texNameLower] = entry;
    return entry;
}

void RwGlesWorldRenderer::onDrawFrame() {
    if (!m_glInitialized || !m_program) {
        return;
    }

    const double tNow = nowSeconds();
    const double rawDtSec = (m_lastFrameTimeSec > 0.0) ? (tNow - m_lastFrameTimeSec) : (1.0 / 60.0);
    const float dt = std::clamp(static_cast<float>(rawDtSec), 0.001f, 0.1f);
    m_lastFrameTimeSec = tNow;
    ++m_frameCounter;

    // Mesure réelle des FPS et temps de frame (P50/avg/P95) sur fenêtre glissante de 60 frames
    const float rawFrameMs = std::clamp(static_cast<float>(rawDtSec * 1000.0), 1.0f, 500.0f);
    m_frameTimesMs[m_frameTimeHead] = rawFrameMs;
    m_frameTimeHead = (m_frameTimeHead + 1u) % m_frameTimesMs.size();
    if (m_frameTimeCount < m_frameTimesMs.size()) {
        ++m_frameTimeCount;
    }
    float measuredFpsNow = m_measuredFps;
    float avgMsNow = m_avgFrameMs;
    float p95MsNow = m_p95FrameMs;
    if (m_frameTimeCount >= 4u && (m_frameCounter % 6u == 0u || m_frameTimeCount < 16u)) {
        std::array<float, 60> sorted{};
        float sumMs = 0.0f;
        for (std::size_t i = 0; i < m_frameTimeCount; ++i) {
            sorted[i] = m_frameTimesMs[i];
            sumMs += sorted[i];
        }
        std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(m_frameTimeCount));
        avgMsNow = sumMs / static_cast<float>(m_frameTimeCount);
        measuredFpsNow = (avgMsNow > 0.1f) ? (1000.0f / avgMsNow) : 0.0f;
        const std::size_t p95Idx = std::min(
            m_frameTimeCount - 1u,
            static_cast<std::size_t>(static_cast<float>(m_frameTimeCount) * 0.95f));
        p95MsNow = sorted[p95Idx];
    }

    bool doReset = false;
    bool thirdPerson = true;
    float moveStrafe = 0.0f, moveFwd = 0.0f, moveVert = 0.0f;
    float yaw = 0.0f, pitch = 0.0f;
    bool sprinting = false;
    float jumpBuf = 0.0f;
    std::string playerSkin = "fam1";
    {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        doReset = m_pendingGlReset;
        m_pendingGlReset = false;
        thirdPerson = m_thirdPersonMode;
        moveStrafe = m_moveStrafe;
        moveFwd = m_moveForward;
        moveVert = m_moveVertical;
        yaw = m_yawDeg;
        pitch = thirdPerson ? std::clamp(m_pitchDeg, -32.0f, 16.0f) : m_pitchDeg;
        m_pitchDeg = pitch;
        sprinting = m_isSprinting;
        jumpBuf = m_jumpBufferSec;
        m_jumpBufferSec = std::max(0.0f, m_jumpBufferSec - dt);
        playerSkin = m_playerSkinLower;
    }

    if (doReset) {
        for (auto& [k, gm] : m_gpuMeshes) {
            if (gm.vbo) glDeleteBuffers(1, &gm.vbo);
            for (auto& sm : gm.subMeshes) {
                if (sm.ibo) glDeleteBuffers(1, &sm.ibo);
            }
        }
        m_gpuMeshes.clear();
        for (auto& [k, gt] : m_gpuTextures) {
            if (gt.id && gt.id != m_whiteTex) glDeleteTextures(1, &gt.id);
        }
        m_gpuTextures.clear();
    }

    // Ciel Los Santos propre (aucun cube fictif si aucun jeu utilisateur n'est monté)
    glClearColor(0.46f, 0.67f, 0.89f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    if (!m_streamer.isMounted()) {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        m_lastDrawCalls = 0;
        m_lastTrianglesRendered = 0;
        m_lastInstancesVisible = 0;
        return;
    }

    refreshVisibleInstancesIfNeeded();

    std::vector<mta_port::rw::RwMapInstance> instances;
    std::vector<DynamicRenderEntity> dynEntities;
    {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        instances = m_visibleInstances;
        dynEntities = m_dynamicEntities;
    }

    const float yawRad = yaw * kDegToRad;
    const float pitchRad = pitch * kDegToRad;
    const float dirX = std::cos(yawRad) * std::cos(pitchRad);
    const float dirY = std::sin(yawRad) * std::cos(pitchRad);
    const float dirZ = std::sin(pitchRad);

    float cx = 0.0f, cy = 0.0f, cz = 0.0f;
    float lookTargetX = 0.0f, lookTargetY = 0.0f, lookTargetZ = 0.0f;
    float px = 0.0f, py = 0.0f, pz = 0.0f, pHeading = 180.0f;
    float animTime = 0.0f;
    std::string activeAnim = "idle_stance";
    bool animLoop = true;
    bool animStripVertRoot = false;

    if (thirdPerson) {
        float velZ = 0.0f;
        bool grounded = false;
        bool needSnap = false;
        float coyoteSec = 0.0f;
        float airSec = 0.0f;
        float landAnimSec = 0.0f;
        float safeX = 0.0f, safeY = 0.0f, safeZ = 0.0f;
        bool hasSafe = false;
        uint64_t startTeleportEpoch = 0;
        {
            std::lock_guard<std::mutex> lock(m_stateMutex);
            startTeleportEpoch = m_teleportEpoch;
            px = m_playerX;
            py = m_playerY;
            pz = m_playerZ;
            pHeading = m_playerHeadingDeg;
            velZ = m_playerVelZ;
            grounded = m_isGrounded;
            needSnap = m_needsGroundSnap;
            coyoteSec = m_coyoteTimerSec;
            airSec = m_airTimeSec;
            landAnimSec = m_landAnimTimerSec;
            safeX = m_lastSafeX;
            safeY = m_lastSafeY;
            safeZ = m_lastSafeZ;
            hasSafe = m_hasLastSafe;
        }

        // Déplacement horizontal relatif à la caméra (identique à GTA San Andreas)
        const float camFwdX = std::cos(yawRad);
        const float camFwdY = std::sin(yawRad);
        const float camRightX = std::sin(yawRad);
        const float camRightY = -std::cos(yawRad);

        float wishX = camFwdX * moveFwd + camRightX * moveStrafe;
        float wishY = camFwdY * moveFwd + camRightY * moveStrafe;
        const float wishMag = std::sqrt(wishX * wishX + wishY * wishY);
        const bool isMoving = (wishMag > 0.08f);

        float desiredX = px;
        float desiredY = py;
        if (isMoving) {
            wishX /= wishMag;
            wishY /= wishMag;
            const float targetHeading = std::atan2(wishY, wishX) * (180.0f / kPi);
            float deltaAng = targetHeading - pHeading;
            while (deltaAng > 180.0f) deltaAng -= 360.0f;
            while (deltaAng < -180.0f) deltaAng += 360.0f;
            pHeading += deltaAng * std::min(1.0f, 11.0f * dt);

            const float clampedMag = std::min(1.0f, wishMag);
            const float baseSpeed = sprinting ? 7.6f : ((clampedMag > 0.72f) ? 5.1f : 2.35f);
            // Légère réduction du contrôle aérien pour un saut crédible style GTA:SA
            const float speed = grounded ? baseSpeed : (baseSpeed * 0.82f);
            desiredX = px + wishX * speed * dt;
            desiredY = py + wishY * speed * dt;
        }

        // Résolution de collision capsule 3D multi-niveaux (glissement murs + arêtes piliers + dépénétration)
        // Exécutée aussi à l'arrêt pour empêcher le joueur de rester encastré dans une paroi.
        if (!needSnap) {
            float resolvedX = desiredX;
            float resolvedY = desiredY;
            m_streamer.resolveHorizontalCapsuleMove(
                instances, px, py, pz, desiredX, desiredY, 0.38f, resolvedX, resolvedY);
            px = resolvedX;
            py = resolvedY;
        } else {
            px = desiredX;
            py = desiredY;
        }

        // Mise à jour timers saut (coyote time 120 ms + atterrissage)
        landAnimSec = std::max(0.0f, landAnimSec - dt);
        if (grounded) {
            coyoteSec = 0.12f;
            airSec = 0.0f;
            safeX = px;
            safeY = py;
            safeZ = pz;
            hasSafe = true;
        } else {
            coyoteSec = std::max(0.0f, coyoteSec - dt);
            airSec += dt;
        }

        // Déclenchement saut réactif (jump buffer + coyote time)
        if (jumpBuf > 0.0f && coyoteSec > 0.0f && velZ <= 0.5f) {
            velZ = 6.2f;
            grounded = false;
            needSnap = false;
            coyoteSec = 0.0f;
            airSec = 0.0f;
            landAnimSec = 0.0f;
            {
                std::lock_guard<std::mutex> lock(m_stateMutex);
                m_jumpBufferSec = 0.0f;
            }
        }

        // Gravité, collision plafond/arches et détection exacte du sol RenderWare
        if (needSnap) {
            float groundZ = pz;
            if (m_streamer.queryGroundHeight(instances, px, py, pz, groundZ, 3.5f, true)) {
                pz = groundZ;
                velZ = 0.0f;
                grounded = true;
                needSnap = false;
                safeX = px; safeY = py; safeZ = pz; hasSafe = true;
            } else {
                velZ = 0.0f;
            }
        } else if (grounded) {
            float groundZ = pz;
            const bool hasGround = m_streamer.queryGroundHeight(
                instances, px, py, pz, groundZ, 0.48f, false);
            if (hasGround && groundZ <= pz + 0.48f && groundZ >= pz - 0.42f) {
                // Adhérence fluide aux pentes, trottoirs et escaliers (montée & descente sans faux saut)
                pz = groundZ;
                velZ = 0.0f;
                grounded = true;
            } else if (hasGround && groundZ < pz - 0.42f) {
                // Bordure franche / chute d'un trottoir haut ou d'un toit
                grounded = false;
                velZ = -0.6f;
                airSec = 0.0f;
            } else {
                // Tuile en cours de chargement : conserve l'altitude au sol
                velZ = 0.0f;
                grounded = true;
            }
        } else {
            // Phase aérienne (saut ou chute) : gravité réelle + blocage plafond + atterrissage propre
            velZ = std::max(velZ - 19.2f * dt, -26.0f);
            float nextZ = pz + velZ * dt;

            // Collision plafond / arche / balcon en montée (évite de traverser les plafonds ou monter sur les toits)
            if (velZ > 0.0f) {
                const float headStartZ = pz + 1.05f;
                const float headEndZ = nextZ + 1.82f;
                float minCeilHit = headEndZ - headStartZ;
                bool hitCeil = false;
                static constexpr float kHeadOffsets[3][2] = {
                    { 0.0f,  0.0f},
                    { 0.16f, 0.0f},
                    {-0.16f, 0.0f}
                };
                for (const auto& ho : kHeadOffsets) {
                    float hd = minCeilHit;
                    if (m_streamer.raycastWorldSegment(
                            instances,
                            px + ho[0], py + ho[1], headStartZ,
                            px + ho[0], py + ho[1], headEndZ,
                            hd)) {
                        if (hd < minCeilHit) {
                            minCeilHit = hd;
                            hitCeil = true;
                        }
                    }
                }
                if (hitCeil) {
                    const float maxFootZ = headStartZ + minCeilHit - 1.84f;
                    nextZ = std::min(nextZ, std::max(pz, maxFootZ));
                    velZ = 0.0f;
                }
            }

            // En l'air, maxStepUp réduit (0.12m) : ne téléporte jamais vers une corniche/toit au-dessus des pieds
            float groundZ = pz;
            const bool hasGround = m_streamer.queryGroundHeight(
                instances, px, py, pz, groundZ, 0.12f, false);
            if (hasGround && velZ <= 0.0f && nextZ <= groundZ + 0.06f && pz >= groundZ - 0.55f) {
                pz = groundZ;
                velZ = 0.0f;
                grounded = true;
                if (airSec > 0.22f) {
                    landAnimSec = 0.18f;
                }
            } else {
                pz = nextZ;
                grounded = false;
                // Filet de sécurité anti-chute infinie hors map non chargée
                if (hasSafe && (airSec > 3.5f || pz < safeZ - 40.0f)) {
                    px = safeX;
                    py = safeY;
                    pz = safeZ;
                    velZ = 0.0f;
                    grounded = true;
                    airSec = 0.0f;
                }
            }
        }

        // Sélection du clip anim/ped.ifp (clips de saut non-bouclés + root vertical maîtrisé par la physique)
        if (!grounded) {
            animLoop = false;
            animStripVertRoot = true;
            if (velZ > 1.2f && airSec < 0.26f && m_streamer.pedAnimations().findAnimation("jump_launch")) {
                activeAnim = "jump_launch";
            } else {
                activeAnim = "jump_glide";
            }
        } else if (landAnimSec > 0.0f && !isMoving && m_streamer.pedAnimations().findAnimation("jump_land")) {
            animLoop = false;
            animStripVertRoot = true;
            activeAnim = "jump_land";
        } else if (!isMoving) {
            activeAnim = "idle_stance";
        } else if (sprinting) {
            activeAnim = "sprint_civi";
        } else if (wishMag > 0.72f) {
            activeAnim = "run_player";
        } else {
            activeAnim = "walk_player";
        }

        // Caméra 3e personne style GTA San Andreas avec Spring Arm anti-obstacles & amortissement doux
        constexpr float kCamDesiredDist = 3.85f;
        constexpr float kCamMinDist = 0.80f;
        constexpr float kCamWallMargin = 0.32f;

        float prevSpringDist = kCamDesiredDist;
        float prevPivotZ = pz + 1.50f;
        {
            std::lock_guard<std::mutex> lock(m_stateMutex);
            prevSpringDist = m_camSpringDist;
            prevPivotZ = m_camPivotZ;
        }

        const float desiredPivotZ = pz + 1.50f;
        const float pivotAlpha = needSnap ? 1.0f : (1.0f - std::exp(-14.0f * dt));
        const float smoothPivotZ = (std::abs(desiredPivotZ - prevPivotZ) > 3.0f)
            ? desiredPivotZ
            : (prevPivotZ + (desiredPivotZ - prevPivotZ) * pivotAlpha);

        lookTargetX = px;
        lookTargetY = py;
        lookTargetZ = smoothPivotZ;

        // Sonde Spring Arm : rayon central + 2 sondes latérales (±0.18m) pour éviter tout clipping near-plane
        const float armEndX = lookTargetX - dirX * kCamDesiredDist;
        const float armEndY = lookTargetY - dirY * kCamDesiredDist;
        const float armEndZ = lookTargetZ - dirZ * kCamDesiredDist;

        float minHitDist = kCamDesiredDist;
        bool springBlocked = false;
        auto probeArm = [&](float offRight) {
            const float ox = lookTargetX + camRightX * offRight;
            const float oy = lookTargetY + camRightY * offRight;
            const float ex = armEndX + camRightX * offRight;
            const float ey = armEndY + camRightY * offRight;
            float hitD = kCamDesiredDist;
            if (m_streamer.raycastWorldSegment(instances, ox, oy, lookTargetZ, ex, ey, armEndZ, hitD)) {
                if (hitD < minHitDist) {
                    minHitDist = hitD;
                    springBlocked = true;
                }
            }
        };
        probeArm(0.0f);
        probeArm(-0.18f);
        probeArm(+0.18f);

        const float targetSpringDist = springBlocked
            ? std::clamp(minHitDist - kCamWallMargin, kCamMinDist, kCamDesiredDist)
            : kCamDesiredDist;

        // Amortissement asymétrique : rapprochement réactif contre un mur, recul progressif sans à-coup
        const float springRate = (targetSpringDist < prevSpringDist) ? 18.0f : 5.5f;
        const float springAlpha = 1.0f - std::exp(-springRate * dt);
        const float smoothSpringDist = prevSpringDist + (targetSpringDist - prevSpringDist) * springAlpha;

        cx = lookTargetX - dirX * smoothSpringDist;
        cy = lookTargetY - dirY * smoothSpringDist;
        cz = std::max(pz + 0.42f, lookTargetZ - dirZ * smoothSpringDist);

        {
            std::lock_guard<std::mutex> lock(m_stateMutex);
            // N'écrase jamais un teleportTo() appelé concurremment par le thread UI pendant la frame
            if (m_teleportEpoch == startTeleportEpoch) {
                m_playerX = px;
                m_playerY = py;
                m_playerZ = pz;
                m_playerVelZ = velZ;
                m_playerHeadingDeg = pHeading;
                m_isGrounded = grounded;
                m_needsGroundSnap = needSnap;
                m_coyoteTimerSec = coyoteSec;
                m_airTimeSec = airSec;
                m_landAnimTimerSec = landAnimSec;
                m_lastSafeX = safeX;
                m_lastSafeY = safeY;
                m_lastSafeZ = safeZ;
                m_hasLastSafe = hasSafe;
                m_camSpringDist = smoothSpringDist;
                m_camPivotZ = smoothPivotZ;
                m_camSpringBlocked = springBlocked;
                m_camX = cx;
                m_camY = cy;
                m_camZ = cz;
            }
            if (m_activeAnimName != activeAnim) {
                m_activeAnimName = activeAnim;
                m_animTimeSec = 0.0f;
            } else {
                m_animTimeSec += dt;
            }
            animTime = m_animTimeSec;
        }
    } else {
        std::lock_guard<std::mutex> lock(m_stateMutex);
        const float rightX = std::sin(yawRad);
        const float rightY = -std::cos(yawRad);
        const float moveSpeed = 24.0f;
        m_camX += (dirX * moveFwd + rightX * moveStrafe) * moveSpeed * dt;
        m_camY += (dirY * moveFwd + rightY * moveStrafe) * moveSpeed * dt;
        m_camZ += (dirZ * moveFwd + moveVert * 0.6f) * moveSpeed * dt;
        cx = m_camX; cy = m_camY; cz = m_camZ;
        lookTargetX = cx + dirX;
        lookTargetY = cy + dirY;
        lookTargetZ = cz + dirZ;
    }

    const float aspect = static_cast<float>(m_viewportW) / static_cast<float>(std::max(1, m_viewportH));
    const Mat4 proj = perspectiveMat4(68.0f, aspect, 0.20f, 420.0f);
    const Mat4 view = lookAtZUp(cx, cy, cz, lookTargetX, lookTargetY, lookTargetZ);
    const Mat4 vp = mulMat4(proj, view);
    const FrustumPlanes frustum = extractFrustumPlanes(vp);

    glUseProgram(m_program);
    glUniform3f(m_uCamPosLoc, cx, cy, cz);
    glUniform1i(m_uTexLoc, 0);
    glActiveTexture(GL_TEXTURE0);

    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glEnableVertexAttribArray(3);

    int meshUploadBudget = 12;
    int texUploadBudget = 16;
    uint32_t drawCalls = 0;
    uint32_t trisRendered = 0;
    uint32_t instancesCulled = 0;

    struct DeferredAlphaDraw {
        const GpuMesh* mesh;
        const GpuSubMesh* subMesh;
        GLuint texId;
        Mat4 model;
        Mat4 mvp;
    };
    std::vector<DeferredAlphaDraw> alphaDraws;
    alphaDraws.reserve(128u);
    glDisable(GL_BLEND);
    glUniform1f(m_uAlphaTestLoc, 0.0f);

    for (const auto& inst : instances) {
        GpuMesh* gm = getOrUploadGpuMesh(inst.modelNameLower, meshUploadBudget);
        if (!gm) continue;

        const Mat4 model = buildInstanceModelMatrix(inst);
        // Frustum culling 6 plans sur la sphère englobante monde (élimine ~60% des draw calls hors écran)
        const float bx = model[0] * gm->boundCenter[0] + model[4] * gm->boundCenter[1] + model[8]  * gm->boundCenter[2] + model[12];
        const float by = model[1] * gm->boundCenter[0] + model[5] * gm->boundCenter[1] + model[9]  * gm->boundCenter[2] + model[13];
        const float bz = model[2] * gm->boundCenter[0] + model[6] * gm->boundCenter[1] + model[10] * gm->boundCenter[2] + model[14];
        if (!sphereInFrustum(frustum, bx, by, bz, gm->boundRadius + 1.5f)) {
            ++instancesCulled;
            continue;
        }

        const Mat4 mvp = mulMat4(vp, model);
        glUniformMatrix4fv(m_uModelLoc, 1, GL_FALSE, model.data());
        glUniformMatrix4fv(m_uMvpLoc, 1, GL_FALSE, mvp.data());

        glBindBuffer(GL_ARRAY_BUFFER, gm->vbo);
        const GLsizei stride = static_cast<GLsizei>(sizeof(mta_port::rw::RwVertex));
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride,
                              reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, px)));
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
                              reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, nx)));
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride,
                              reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, u)));
        glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride,
                              reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, r)));

        const auto* def = m_streamer.world().findModelDef(inst.modelId);
        const std::string txdHint = def ? def->txdNameLower : "";

        for (const auto& sm : gm->subMeshes) {
            const GpuTexture gt = getOrUploadGpuTexture(sm.textureNameLower, txdHint, texUploadBudget);
            if (gt.hasAlpha || sm.diffuse[3] < 0.98f) {
                alphaDraws.push_back(DeferredAlphaDraw{gm, &sm, gt.id, model, mvp});
                continue;
            }
            glBindTexture(GL_TEXTURE_2D, gt.id);
            glUniform4fv(m_uDiffuseLoc, 1, sm.diffuse);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sm.ibo);
            glDrawElements(GL_TRIANGLES, sm.indexCount, GL_UNSIGNED_INT, nullptr);
            ++drawCalls;
            trisRendered += static_cast<uint32_t>(sm.indexCount / 3);
        }
    }

    // Passe 2 : entités multijoueurs MTA temps réel (véhicules, joueurs distants, peds, objets)
    if (!alphaDraws.empty()) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUniform1f(m_uAlphaTestLoc, 0.35f);
        const GLsizei astride = static_cast<GLsizei>(sizeof(mta_port::rw::RwVertex));
        for (const auto& ad : alphaDraws) {
            glBindBuffer(GL_ARRAY_BUFFER, ad.mesh->vbo);
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, astride,
                                  reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, px)));
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, astride,
                                  reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, nx)));
            glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, astride,
                                  reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, u)));
            glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, astride,
                                  reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, r)));
            glUniformMatrix4fv(m_uModelLoc, 1, GL_FALSE, ad.model.data());
            glUniformMatrix4fv(m_uMvpLoc, 1, GL_FALSE, ad.mvp.data());
            glBindTexture(GL_TEXTURE_2D, ad.texId);
            glUniform4fv(m_uDiffuseLoc, 1, ad.subMesh->diffuse);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ad.subMesh->ibo);
            glDrawElements(GL_TRIANGLES, ad.subMesh->indexCount, GL_UNSIGNED_INT, nullptr);
            ++drawCalls;
            trisRendered += static_cast<uint32_t>(ad.subMesh->indexCount / 3);
        }
    }
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    // Passe 2A : Personnage jouable 3e personne animé par RpSkin + RpHAnim + anim/ped.ifp
    if (thirdPerson) {
        int playerMeshBudget = 4;
        int playerTexBudget = 8;
        std::string resolvedSkin = playerSkin;
        GpuMesh* playerGm = getOrUploadGpuMesh(resolvedSkin, playerMeshBudget);
        if (!playerGm && resolvedSkin != "fam1") {
            resolvedSkin = "fam1";
            playerGm = getOrUploadGpuMesh(resolvedSkin, playerMeshBudget);
        }
        if (!playerGm && resolvedSkin != "male01") {
            resolvedSkin = "male01";
            playerGm = getOrUploadGpuMesh(resolvedSkin, playerMeshBudget);
        }

        if (playerGm) {
            GLuint drawVbo = playerGm->vbo;
            auto cpuPed = m_streamer.loadModelMesh(resolvedSkin);
            if (cpuPed && cpuPed->isSkinned()) {
                const auto* clip = m_streamer.pedAnimations().findAnimation(activeAnim);
                if (!clip) {
                    clip = m_streamer.pedAnimations().findAnimation("idle_stance");
                }
                if (mta_port::rw::evaluateSkinnedMesh(
                        *cpuPed, clip, animTime, true, m_playerSkinnedVerts, animLoop, animStripVertRoot) &&
                    !m_playerSkinnedVerts.empty()) {
                    const std::size_t needBytes = m_playerSkinnedVerts.size() * sizeof(mta_port::rw::RwVertex);
                    if (!m_playerSkinnedVbo) {
                        glGenBuffers(1, &m_playerSkinnedVbo);
                    }
                    glBindBuffer(GL_ARRAY_BUFFER, m_playerSkinnedVbo);
                    if (needBytes > m_playerSkinnedVboCap) {
                        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(needBytes),
                                     m_playerSkinnedVerts.data(), GL_DYNAMIC_DRAW);
                        m_playerSkinnedVboCap = needBytes;
                    } else {
                        glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(needBytes),
                                        m_playerSkinnedVerts.data());
                    }
                    drawVbo = m_playerSkinnedVbo;
                }
            }

            // Centre pelvis à +0.96m au-dessus du sol (pieds à local Z = -0.96 dans IDLE/WALK)
            const Mat4 model = buildEulerModelMatrix(px, py, pz + 0.96f, 0.0f, 0.0f, pHeading - 90.0f);
            const Mat4 mvp = mulMat4(vp, model);
            glUniformMatrix4fv(m_uModelLoc, 1, GL_FALSE, model.data());
            glUniformMatrix4fv(m_uMvpLoc, 1, GL_FALSE, mvp.data());

            glBindBuffer(GL_ARRAY_BUFFER, drawVbo);
            const GLsizei pstride = static_cast<GLsizei>(sizeof(mta_port::rw::RwVertex));
            glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, pstride,
                                  reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, px)));
            glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, pstride,
                                  reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, nx)));
            glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, pstride,
                                  reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, u)));
            glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, pstride,
                                  reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, r)));

            for (const auto& sm : playerGm->subMeshes) {
                const GpuTexture gt = getOrUploadGpuTexture(sm.textureNameLower, resolvedSkin, playerTexBudget);
                glUniform1f(m_uAlphaTestLoc, (gt.hasAlpha || sm.diffuse[3] < 0.98f) ? 0.25f : 0.0f);
                glBindTexture(GL_TEXTURE_2D, gt.id);
                glUniform4fv(m_uDiffuseLoc, 1, sm.diffuse);
                glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sm.ibo);
                glDrawElements(GL_TRIANGLES, sm.indexCount, GL_UNSIGNED_INT, nullptr);
                ++drawCalls;
                trisRendered += static_cast<uint32_t>(sm.indexCount / 3);
            }
        }
    }

    // Passe 2B : entités multijoueurs MTA temps réel (véhicules, joueurs distants, peds, objets)
    int dynMeshBudget = 6;
    int dynTexBudget = 8;
    uint32_t dynRendered = 0;

    for (const auto& ent : dynEntities) {
        const float dx = ent.x - cx;
        const float dy = ent.y - cy;
        const float dz = ent.z - cz;
        if (dx * dx + dy * dy + dz * dz > 220.0f * 220.0f) {
            continue;
        }

        std::string modelNameLower;
        std::string txdHint;
        if (const auto* def = m_streamer.world().findModelDef(ent.modelId)) {
            modelNameLower = def->modelNameLower;
            txdHint = def->txdNameLower;
        }
        // Skin 0 (CJ) référence "null" dans peds.ide (pièces player.img) : fallback vers un vrai ped .dff
        if ((ent.entityType == 1u || ent.entityType == 14u) &&
            (modelNameLower.empty() || modelNameLower == "null")) {
            modelNameLower = "fam1";
            txdHint = "fam1";
        }
        if (modelNameLower.empty() || modelNameLower == "null") {
            continue;
        }

        GpuMesh* gm = getOrUploadGpuMesh(modelNameLower, dynMeshBudget);
        if (!gm && (ent.entityType == 1u || ent.entityType == 14u) && modelNameLower != "male01") {
            gm = getOrUploadGpuMesh("male01", dynMeshBudget);
            txdHint = "male01";
        }
        if (!gm) continue;

        const Mat4 model = buildEulerModelMatrix(
            ent.x, ent.y, ent.z, ent.rotDegX, ent.rotDegY, ent.rotDegZ);
        const Mat4 mvp = mulMat4(vp, model);
        glUniformMatrix4fv(m_uModelLoc, 1, GL_FALSE, model.data());
        glUniformMatrix4fv(m_uMvpLoc, 1, GL_FALSE, mvp.data());

        glBindBuffer(GL_ARRAY_BUFFER, gm->vbo);
        const GLsizei stride = static_cast<GLsizei>(sizeof(mta_port::rw::RwVertex));
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride,
                              reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, px)));
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
                              reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, nx)));
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride,
                              reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, u)));
        glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride,
                              reinterpret_cast<const void*>(offsetof(mta_port::rw::RwVertex, r)));

        for (const auto& sm : gm->subMeshes) {
            const GpuTexture gt = getOrUploadGpuTexture(sm.textureNameLower, txdHint, dynTexBudget);
            glUniform1f(m_uAlphaTestLoc, (gt.hasAlpha || sm.diffuse[3] < 0.98f) ? 0.25f : 0.0f);
            glBindTexture(GL_TEXTURE_2D, gt.id);
            float diff[4] = {sm.diffuse[0], sm.diffuse[1], sm.diffuse[2], sm.diffuse[3]};
            // Couleur primaire véhicule GTA:SA (marqueur RenderWare RGB 60,255,0 -> couleur MTA synchronisée)
            if (ent.entityType == 2u && diff[0] < 0.30f && diff[1] > 0.90f && diff[2] < 0.15f) {
                diff[0] = ent.tintR;
                diff[1] = ent.tintG;
                diff[2] = ent.tintB;
            }
            glUniform4fv(m_uDiffuseLoc, 1, diff);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, sm.ibo);
            glDrawElements(GL_TRIANGLES, sm.indexCount, GL_UNSIGNED_INT, nullptr);
            ++drawCalls;
            trisRendered += static_cast<uint32_t>(sm.indexCount / 3);
        }
        ++dynRendered;
    }

    glDisableVertexAttribArray(0);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
    glDisableVertexAttribArray(3);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

    std::lock_guard<std::mutex> lock(m_stateMutex);
    m_lastDrawCalls = drawCalls;
    m_lastTrianglesRendered = trisRendered;
    m_lastInstancesVisible = static_cast<uint32_t>(instances.size());
    m_lastInstancesCulled = instancesCulled;
    m_lastDynamicRendered = dynRendered;
    m_measuredFps = measuredFpsNow;
    m_avgFrameMs = avgMsNow;
    m_p95FrameMs = p95MsNow;
}

std::string RwGlesWorldRenderer::buildRendererSnapshotJson() const {
    const std::string rwJson = m_streamer.buildStatsJson();
    std::lock_guard<std::mutex> lock(m_stateMutex);
    std::ostringstream os;
    os << "{"
       << "\"cam_x\":" << m_camX << ","
       << "\"cam_y\":" << m_camY << ","
       << "\"cam_z\":" << m_camZ << ","
       << "\"player_x\":" << m_playerX << ","
       << "\"player_y\":" << m_playerY << ","
       << "\"player_z\":" << m_playerZ << ","
       << "\"third_person\":" << (m_thirdPersonMode ? "true" : "false") << ","
       << "\"player_skin\":\"" << m_playerSkinLower << "\","
       << "\"player_anim\":\"" << m_activeAnimName << "\","
       << "\"grounded\":" << (m_isGrounded ? "true" : "false") << ","
       << "\"yaw\":" << m_yawDeg << ","
       << "\"pitch\":" << m_pitchDeg << ","
       << "\"spring_arm_dist\":" << m_camSpringDist << ","
       << "\"spring_arm_blocked\":" << (m_camSpringBlocked ? "true" : "false") << ","
       << "\"measured_fps\":" << m_measuredFps << ","
       << "\"avg_frame_ms\":" << m_avgFrameMs << ","
       << "\"p95_frame_ms\":" << m_p95FrameMs << ","
       << "\"instances_visible\":" << m_lastInstancesVisible << ","
       << "\"instances_culled\":" << m_lastInstancesCulled << ","
       << "\"dynamic_entities_rendered\":" << m_lastDynamicRendered << ","
       << "\"draw_calls\":" << m_lastDrawCalls << ","
       << "\"triangles_rendered\":" << m_lastTrianglesRendered << ","
       << "\"gpu_meshes\":" << m_gpuMeshes.size() << ","
       << "\"gpu_textures\":" << m_gpuTextures.size() << ","
       << "\"streamer\":" << rwJson
       << "}";
    return os.str();
}

}  // namespace mta_port::android_gl
