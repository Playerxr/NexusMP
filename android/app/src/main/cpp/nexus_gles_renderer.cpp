#include "nexus_gles_renderer.hpp"

#include <android/log.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>

#define NEXUS_GFX_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "NexusMP-GLES", __VA_ARGS__)
#define NEXUS_GFX_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "NexusMP-GLES", __VA_ARGS__)

namespace nexus::android_gfx {

namespace {

constexpr const char* kVertexShaderSrc = R"(#version 300 es
precision highp float;
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;

uniform mat4 uMvp;
uniform mat4 uModel;

out vec3 vWorldNormal;
out vec3 vWorldPos;

void main() {
    vec4 wp = uModel * vec4(aPos, 1.0);
    vWorldPos = wp.xyz;
    vWorldNormal = normalize(mat3(uModel) * aNormal);
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)";

constexpr const char* kFragmentShaderSrc = R"(#version 300 es
precision highp float;

in vec3 vWorldNormal;
in vec3 vWorldPos;

uniform vec4 uColor;
uniform float uEmissive;
uniform vec3 uFogColor;
uniform vec3 uCamPos;

out vec4 fragColor;

void main() {
    vec3 N = normalize(vWorldNormal);
    vec3 L = normalize(vec3(0.45, 0.82, 0.35));
    vec3 V = normalize(uCamPos - vWorldPos);
    vec3 H = normalize(L + V);

    float diff = max(dot(N, L), 0.0);
    float hemi = 0.5 * (N.y + 1.0);
    vec3 ambient = mix(vec3(0.14, 0.16, 0.22), vec3(0.36, 0.40, 0.50), hemi);
    float spec = pow(max(dot(N, H), 0.0), 28.0) * 0.28;

    vec3 lit = uColor.rgb * (ambient + diff * 0.78) + vec3(spec);
    vec3 base = mix(lit, uColor.rgb * 1.25, clamp(uEmissive, 0.0, 1.0));

    float dist = length(uCamPos - vWorldPos);
    float fog = clamp((dist - 32.0) / 88.0, 0.0, 0.92);
    vec3 finalRgb = mix(base, uFogColor, fog);

    fragColor = vec4(finalRgb, uColor.a);
}
)";

// Convert NexusMP world (x right, y forward, z up) to OpenGL (x right, y up, z backward)
inline core::Vec3 toGlPos(const core::Vec3& worldPos) noexcept {
    return {worldPos.x, worldPos.z, -worldPos.y};
}

inline float yawFromForward(const core::Vec3& fwd) noexcept {
    if (fwd.x * fwd.x + fwd.y * fwd.y < 1e-4f) return 0.0f;
    return -std::atan2(fwd.x, fwd.y);
}

} // namespace

GlesWorldRenderer::~GlesWorldRenderer() {
    release();
}

GLuint GlesWorldRenderer::compileShader(GLenum type, const char* source) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &source, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char logBuf[512]{};
        glGetShaderInfoLog(sh, sizeof(logBuf), nullptr, logBuf);
        NEXUS_GFX_LOGE("Shader compile failed: %s", logBuf);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

void GlesWorldRenderer::buildUnitCubeVao() {
    // 36 vertices (position xyz + normal xyz), unit cube centered at origin [-0.5 .. +0.5]
    static constexpr float kCubeVerts[] = {
        // Front (+Z)
        -0.5f, -0.5f,  0.5f,  0,  0,  1,   0.5f, -0.5f,  0.5f,  0,  0,  1,   0.5f,  0.5f,  0.5f,  0,  0,  1,
        -0.5f, -0.5f,  0.5f,  0,  0,  1,   0.5f,  0.5f,  0.5f,  0,  0,  1,  -0.5f,  0.5f,  0.5f,  0,  0,  1,
        // Back (-Z)
         0.5f, -0.5f, -0.5f,  0,  0, -1,  -0.5f, -0.5f, -0.5f,  0,  0, -1,  -0.5f,  0.5f, -0.5f,  0,  0, -1,
         0.5f, -0.5f, -0.5f,  0,  0, -1,  -0.5f,  0.5f, -0.5f,  0,  0, -1,   0.5f,  0.5f, -0.5f,  0,  0, -1,
        // Left (-X)
        -0.5f, -0.5f, -0.5f, -1,  0,  0,  -0.5f, -0.5f,  0.5f, -1,  0,  0,  -0.5f,  0.5f,  0.5f, -1,  0,  0,
        -0.5f, -0.5f, -0.5f, -1,  0,  0,  -0.5f,  0.5f,  0.5f, -1,  0,  0,  -0.5f,  0.5f, -0.5f, -1,  0,  0,
        // Right (+X)
         0.5f, -0.5f,  0.5f,  1,  0,  0,   0.5f, -0.5f, -0.5f,  1,  0,  0,   0.5f,  0.5f, -0.5f,  1,  0,  0,
         0.5f, -0.5f,  0.5f,  1,  0,  0,   0.5f,  0.5f, -0.5f,  1,  0,  0,   0.5f,  0.5f,  0.5f,  1,  0,  0,
        // Top (+Y)
        -0.5f,  0.5f,  0.5f,  0,  1,  0,   0.5f,  0.5f,  0.5f,  0,  1,  0,   0.5f,  0.5f, -0.5f,  0,  1,  0,
        -0.5f,  0.5f,  0.5f,  0,  1,  0,   0.5f,  0.5f, -0.5f,  0,  1,  0,  -0.5f,  0.5f, -0.5f,  0,  1,  0,
        // Bottom (-Y)
        -0.5f, -0.5f, -0.5f,  0, -1,  0,   0.5f, -0.5f, -0.5f,  0, -1,  0,   0.5f, -0.5f,  0.5f,  0, -1,  0,
        -0.5f, -0.5f, -0.5f,  0, -1,  0,   0.5f, -0.5f,  0.5f,  0, -1,  0,  -0.5f, -0.5f,  0.5f,  0, -1,  0,
    };

    glGenVertexArrays(1, &cubeVao_);
    glGenBuffers(1, &cubeVbo_);
    glBindVertexArray(cubeVao_);
    glBindBuffer(GL_ARRAY_BUFFER, cubeVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kCubeVerts), kCubeVerts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
    glBindVertexArray(0);
}

bool GlesWorldRenderer::init() {
    release();

    const GLuint vs = compileShader(GL_VERTEX_SHADER, kVertexShaderSrc);
    const GLuint fs = compileShader(GL_FRAGMENT_SHADER, kFragmentShaderSrc);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }

    program_ = glCreateProgram();
    glAttachShader(program_, vs);
    glAttachShader(program_, fs);
    glLinkProgram(program_);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &linked);
    if (!linked) {
        char logBuf[512]{};
        glGetProgramInfoLog(program_, sizeof(logBuf), nullptr, logBuf);
        NEXUS_GFX_LOGE("Program link failed: %s", logBuf);
        glDeleteProgram(program_);
        program_ = 0;
        return false;
    }

    locMvp_ = glGetUniformLocation(program_, "uMvp");
    locModel_ = glGetUniformLocation(program_, "uModel");
    locColor_ = glGetUniformLocation(program_, "uColor");
    locEmissive_ = glGetUniformLocation(program_, "uEmissive");
    locFogColor_ = glGetUniformLocation(program_, "uFogColor");
    locCamPos_ = glGetUniformLocation(program_, "uCamPos");

    buildUnitCubeVao();
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    initialized_ = true;
    const auto* rendererStr = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    NEXUS_GFX_LOGI("OpenGL ES 3.2 3D World Renderer initialized (%s)", rendererStr ? rendererStr : "unknown");
    return true;
}

void GlesWorldRenderer::resize(int width, int height) {
    viewportWidth_ = std::max(1, width);
    viewportHeight_ = std::max(1, height);
    glViewport(0, 0, viewportWidth_, viewportHeight_);
}

void GlesWorldRenderer::release() {
    if (cubeVbo_) {
        glDeleteBuffers(1, &cubeVbo_);
        cubeVbo_ = 0;
    }
    if (cubeVao_) {
        glDeleteVertexArrays(1, &cubeVao_);
        cubeVao_ = 0;
    }
    if (program_) {
        glDeleteProgram(program_);
        program_ = 0;
    }
    initialized_ = false;
}

void GlesWorldRenderer::drawBox(
    const render::Mat4& viewProj,
    const core::Vec3& glPos,
    const core::Vec3& scale,
    float rotYRad,
    const render::ColorRGBA& color,
    float emissive) {
    const render::Mat4 model = render::Mat4::multiply(
        render::Mat4::translate(glPos),
        render::Mat4::multiply(render::Mat4::rotateY(rotYRad), render::Mat4::scale(scale)));
    const render::Mat4 mvp = render::Mat4::multiply(viewProj, model);

    glUniformMatrix4fv(locMvp_, 1, GL_FALSE, mvp.data());
    glUniformMatrix4fv(locModel_, 1, GL_FALSE, model.data());
    glUniform4f(locColor_, color.r, color.g, color.b, color.a);
    glUniform1f(locEmissive_, emissive);
    glDrawArrays(GL_TRIANGLES, 0, 36);
}

void GlesWorldRenderer::drawCityEnvironment(
    const render::Mat4& viewProj,
    const render::ColorRGBA& primary,
    const render::ColorRGBA& secondary,
    const render::ColorRGBA& accent) {
    // 1. Wide city ground base
    drawBox(viewProj, {0.0f, -0.25f, 0.0f}, {160.0f, 0.5f, 160.0f}, 0.0f, {0.10f, 0.12f, 0.16f, 1.0f});

    // 2. Main North-South & East-West Asphalt Boulevards
    drawBox(viewProj, {0.0f, 0.01f, 0.0f}, {12.0f, 0.04f, 150.0f}, 0.0f, {0.15f, 0.17f, 0.21f, 1.0f});
    drawBox(viewProj, {0.0f, 0.015f, 0.0f}, {150.0f, 0.04f, 12.0f}, 0.0f, {0.15f, 0.17f, 0.21f, 1.0f});

    // 3. Raised Sidewalks framing the 4 city quadrants
    const float quadOffsets[4][2] = {{-22.0f, -22.0f}, {22.0f, -22.0f}, {-22.0f, 22.0f}, {22.0f, 22.0f}};
    for (const auto& q : quadOffsets) {
        drawBox(viewProj, {q[0], 0.08f, q[1]}, {31.0f, 0.18f, 31.0f}, 0.0f, {0.22f, 0.24f, 0.29f, 1.0f});
    }

    // 4. Road dashes along boulevards
    for (int i = -6; i <= 6; ++i) {
        if (i == 0) continue;
        const float d = static_cast<float>(i) * 9.0f;
        drawBox(viewProj, {0.0f, 0.045f, d}, {0.22f, 0.02f, 3.8f}, 0.0f, accent, 0.65f);
        drawBox(viewProj, {d, 0.045f, 0.0f}, {3.8f, 0.02f, 0.22f}, 0.0f, accent, 0.65f);
    }

    // 5. Boulevard streetlights & stylized trees
    for (int i = -3; i <= 3; ++i) {
        if (i == 0) continue;
        const float z = static_cast<float>(i) * 14.0f;
        for (float side : {-7.2f, 7.2f}) {
            // Streetlamp pole + glowing luminaire
            drawBox(viewProj, {side, 2.7f, z}, {0.16f, 5.4f, 0.16f}, 0.0f, {0.28f, 0.32f, 0.38f, 1.0f});
            drawBox(viewProj, {side * 0.90f, 5.35f, z}, {1.2f, 0.14f, 0.28f}, 0.0f, primary, 0.95f);

            // Stylized urban palm / tree
            const float tx = side * 1.32f;
            drawBox(viewProj, {tx, 1.8f, z + 3.2f}, {0.32f, 3.6f, 0.32f}, 0.0f, {0.36f, 0.24f, 0.16f, 1.0f});
            drawBox(viewProj, {tx, 3.9f, z + 3.2f}, {2.2f, 0.9f, 2.2f}, 0.35f, {0.10f, 0.56f, 0.36f, 1.0f});
            drawBox(viewProj, {tx, 4.45f, z + 3.2f}, {1.3f, 0.65f, 1.3f}, 0.78f, {0.14f, 0.68f, 0.42f, 1.0f});
        }
    }

    // 6. Background city skyline towers framing the horizon (themed neon roof trims!)
    struct Tower { float x, z, w, h, d; bool useSecondary; };
    const Tower skyline[] = {
        {-24.0f, -26.0f, 12.0f, 18.0f, 12.0f, false},
        { 25.0f, -26.0f, 13.0f, 24.0f, 11.0f, true},
        {-25.0f,  25.0f, 14.0f, 16.0f, 12.0f, true},
        { 26.0f,  26.0f, 12.0f, 21.0f, 13.0f, false},
        {-42.0f, -12.0f, 10.0f, 28.0f, 10.0f, false},
        { 42.0f,  12.0f, 11.0f, 30.0f, 11.0f, true},
    };
    for (const auto& t : skyline) {
        drawBox(viewProj, {t.x, t.h * 0.5f, t.z}, {t.w, t.h, t.d}, 0.0f, {0.13f, 0.16f, 0.24f, 1.0f});
        const auto& trim = t.useSecondary ? secondary : primary;
        drawBox(viewProj, {t.x, t.h + 0.22f, t.z}, {t.w + 0.35f, 0.44f, t.d + 0.35f}, 0.0f, trim, 0.90f);
        // Illuminated mid-level window belt
        drawBox(viewProj, {t.x, t.h * 0.62f, t.z}, {t.w + 0.12f, 1.1f, t.d + 0.12f}, 0.0f, accent, 0.55f);
    }
}

void GlesWorldRenderer::drawBuildingEntity(
    const render::Mat4& viewProj,
    const core::Element& elem,
    const render::ColorRGBA& primary,
    const render::ColorRGBA& secondary) {
    const core::Vec3 p = toGlPos(elem.position);
    const bool isBank = (elem.tag.find("bank") != std::string::npos);
    const float w = isBank ? 9.5f : 7.5f;
    const float h = isBank ? 8.5f : 5.4f;
    const float d = isBank ? 8.0f : 6.5f;

    // Main architectural facade
    drawBox(viewProj, {p.x, h * 0.5f, p.z}, {w, h, d}, 0.0f, {0.18f, 0.21f, 0.30f, 1.0f});
    // Roof neon/tactical trim
    const auto& roofColor = isBank ? primary : secondary;
    drawBox(viewProj, {p.x, h + 0.20f, p.z}, {w + 0.3f, 0.38f, d + 0.3f}, 0.0f, roofColor, 0.95f);
    // Entrance portal glow
    const bool isOpen = elem.getState("open", "true") == "true";
    const render::ColorRGBA doorColor = isOpen ? render::ColorRGBA{0.10f, 0.92f, 0.52f, 1.0f}
                                               : render::ColorRGBA{0.92f, 0.22f, 0.28f, 1.0f};
    drawBox(viewProj, {p.x, 1.25f, p.z + d * 0.5f + 0.06f}, {2.1f, 2.5f, 0.16f}, 0.0f, doorColor, 0.70f);
    // Illuminated storefront windows
    drawBox(viewProj, {p.x, 3.2f, p.z + d * 0.5f + 0.05f}, {w * 0.78f, 1.0f, 0.12f}, 0.0f, primary, 0.55f);
}

void GlesWorldRenderer::drawVehicleEntity(
    const render::Mat4& viewProj,
    const core::Element& elem,
    const render::ColorRGBA& primary,
    const render::ColorRGBA& secondary,
    float elapsedSec) {
    const core::Vec3 p = toGlPos(elem.position);
    const float rotY = yawFromForward(elem.forward);
    const bool isPolice = (elem.tag.find("police") != std::string::npos || elem.tag.find("cruiser") != std::string::npos);
    const bool isLocked = (elem.getState("locked", "false") == "true");
    const bool engineOn = (elem.getState("engine", "off") == "on");
    const bool doorOpen = (elem.getState("door_open", "false") == "true");

    const render::ColorRGBA bodyColor = isPolice
        ? render::ColorRGBA{0.10f, 0.15f, 0.26f, 1.0f}
        : secondary;
    const render::ColorRGBA cabinColor = isPolice
        ? render::ColorRGBA{0.88f, 0.92f, 0.98f, 1.0f}
        : render::ColorRGBA{0.12f, 0.16f, 0.24f, 1.0f};

    auto localToWorld = [&](float lx, float ly, float lz) -> core::Vec3 {
        const float c = std::cos(rotY);
        const float s = std::sin(rotY);
        return {
            p.x + lx * c + lz * s,
            p.y + ly,
            p.z - lx * s + lz * c
        };
    };

    // Main lower chassis
    drawBox(viewProj, localToWorld(0.0f, 0.62f, 0.0f), {2.05f, 0.66f, 4.35f}, rotY, bodyColor, 0.05f);
    // Upper cabin
    drawBox(viewProj, localToWorld(0.0f, 1.18f, 0.18f), {1.76f, 0.56f, 2.20f}, rotY, cabinColor, 0.04f);

    // 4 wheels
    const float wx[2] = {-0.96f, 0.96f};
    const float wz[2] = {-1.32f, 1.32f};
    for (float x : wx) {
        for (float z : wz) {
            drawBox(viewProj, localToWorld(x, 0.36f, z), {0.34f, 0.72f, 0.72f}, rotY, {0.08f, 0.08f, 0.10f, 1.0f});
        }
    }

    // Visual open left door indicator when unlocked & door_open == "true"
    if (doorOpen) {
        drawBox(viewProj, localToWorld(-1.38f, 0.78f, -0.15f), {0.12f, 0.62f, 1.15f}, rotY + 0.85f, primary, 0.25f);
    }

    // Headlights (bright glow when unlocked or engine ON!)
    const float headlightGlow = engineOn ? 1.0f : (isLocked ? 0.15f : 0.75f);
    const render::ColorRGBA headColor = isLocked
        ? render::ColorRGBA{0.45f, 0.45f, 0.50f, 1.0f}
        : render::ColorRGBA{0.96f, 0.98f, 1.00f, 1.0f};
    drawBox(viewProj, localToWorld(-0.68f, 0.66f, -2.18f), {0.42f, 0.22f, 0.10f}, rotY, headColor, headlightGlow);
    drawBox(viewProj, localToWorld( 0.68f, 0.66f, -2.18f), {0.42f, 0.22f, 0.10f}, rotY, headColor, headlightGlow);

    // Rear taillights
    drawBox(viewProj, localToWorld(-0.68f, 0.68f, 2.18f), {0.44f, 0.20f, 0.10f}, rotY, {0.98f, 0.15f, 0.22f, 1.0f}, 0.85f);
    drawBox(viewProj, localToWorld( 0.68f, 0.68f, 2.18f), {0.44f, 0.20f, 0.10f}, rotY, {0.98f, 0.15f, 0.22f, 1.0f}, 0.85f);

    // Police lightbar alternating flash
    if (isPolice) {
        const bool phase = (std::fmod(elapsedSec * 4.5f, 2.0f) < 1.0f);
        drawBox(viewProj, localToWorld(-0.36f, 1.54f, 0.10f), {0.58f, 0.16f, 0.26f}, rotY,
                {0.05f, 0.65f, 1.0f, 1.0f}, phase ? 1.0f : 0.25f);
        drawBox(viewProj, localToWorld( 0.36f, 1.54f, 0.10f), {0.58f, 0.16f, 0.26f}, rotY,
                {1.0f, 0.14f, 0.24f, 1.0f}, phase ? 0.25f : 1.0f);
    }
}

void GlesWorldRenderer::drawPlayerEntity(
    const render::Mat4& viewProj,
    const core::Element& elem,
    bool isLocal,
    const render::ColorRGBA& primary,
    const render::ColorRGBA& accent) {
    // Hide walking mesh if seated inside a vehicle
    if (!elem.getState("in_vehicle", "").empty()) {
        return;
    }

    const core::Vec3 p = toGlPos(elem.position);
    const float rotY = yawFromForward(elem.forward);
    const bool isPolice = (elem.getState("role", "") == "police" || elem.getState("role", "") == "marshal");
    const bool cuffed = (elem.getState("cuffed", "false") == "true");

    const render::ColorRGBA jacket = isLocal
        ? primary
        : (isPolice ? render::ColorRGBA{0.12f, 0.24f, 0.56f, 1.0f} : accent);

    // Legs
    drawBox(viewProj, {p.x, p.y + 0.45f, p.z}, {0.44f, 0.90f, 0.32f}, rotY, {0.14f, 0.16f, 0.22f, 1.0f});
    // Torso
    drawBox(viewProj, {p.x, p.y + 1.22f, p.z}, {0.58f, 0.72f, 0.34f}, rotY, jacket, isLocal ? 0.18f : 0.08f);
    // Head
    drawBox(viewProj, {p.x, p.y + 1.78f, p.z}, {0.36f, 0.36f, 0.36f}, rotY, {0.88f, 0.72f, 0.60f, 1.0f});

    // Subtle status halo above cuffed citizens
    if (cuffed) {
        drawBox(viewProj, {p.x, p.y + 2.25f, p.z}, {0.45f, 0.10f, 0.45f}, rotY, {1.0f, 0.22f, 0.28f, 1.0f}, 1.0f);
    }
}

void GlesWorldRenderer::render(const RenderSceneSnapshot& scene) {
    if (!initialized_) return;

    const render::ColorRGBA primary = render::ColorRGBA::fromHex(scene.theme.primaryColor, {0.0f, 0.90f, 1.0f, 1.0f});
    const render::ColorRGBA secondary = render::ColorRGBA::fromHex(scene.theme.secondaryColor, {1.0f, 0.16f, 0.52f, 1.0f});
    const render::ColorRGBA accent = render::ColorRGBA::fromHex(scene.theme.accentColor, {1.0f, 0.77f, 0.0f, 1.0f});

    // Dynamic atmospheric sky & fog tinted smoothly from the active ServerProfile theme!
    const float fogR = 0.06f + primary.r * 0.05f + secondary.r * 0.09f;
    const float fogG = 0.07f + primary.g * 0.07f + secondary.g * 0.04f;
    const float fogB = 0.13f + primary.b * 0.12f + secondary.b * 0.07f;

    glClearColor(fogR, fogG, fogB, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    const float aspect = static_cast<float>(viewportWidth_) / static_cast<float>(viewportHeight_);
    const float fovRad = (scene.drivingVehicleId != core::kInvalidEntityId) ? 1.12f : 1.02f;
    const render::Mat4 proj = render::Mat4::perspective(fovRad, aspect, 0.25f, 180.0f);

    core::Vec3 camEye{};
    core::Vec3 camTarget{};

    if (!scene.connected) {
        // Panoramic orbital showcase behind the Multi-Server Hub Launcher
        const float orbitAngle = scene.elapsedSec * 0.22f;
        camEye = {std::sin(orbitAngle) * 24.0f, 12.5f, std::cos(orbitAngle) * 24.0f};
        camTarget = {0.0f, 2.5f, 0.0f};
    } else {
        const core::Vec3 focusGl = toGlPos(scene.focusPos);
        const bool driving = (scene.drivingVehicleId != core::kInvalidEntityId);
        const float camDist = driving ? (8.2f + std::min(scene.speedKmh * 0.03f, 2.4f)) : 5.4f;
        const float pitch = std::clamp(scene.cameraPitchRad, 0.12f, 1.05f);
        const float horiz = camDist * std::cos(pitch);
        const float heightOffset = (driving ? 1.6f : 1.55f) + camDist * std::sin(pitch);

        // Camera behind player along -forward(yaw)
        camTarget = {focusGl.x, focusGl.y + (driving ? 1.15f : 1.45f), focusGl.z};
        camEye = {
            focusGl.x - std::sin(scene.cameraYawRad) * horiz,
            focusGl.y + heightOffset,
            focusGl.z + std::cos(scene.cameraYawRad) * horiz
        };
    }

    const render::Mat4 view = render::Mat4::lookAt(camEye, camTarget, {0.0f, 1.0f, 0.0f});
    const render::Mat4 viewProj = render::Mat4::multiply(proj, view);

    glUseProgram(program_);
    glBindVertexArray(cubeVao_);
    glUniform3f(locFogColor_, fogR, fogG, fogB);
    glUniform3f(locCamPos_, camEye.x, camEye.y, camEye.z);

    drawCityEnvironment(viewProj, primary, secondary, accent);

    // Draw all world entities synchronized from ElementTree
    for (const auto& elem : scene.elements) {
        switch (elem.type) {
            case core::EntityType::Building:
                drawBuildingEntity(viewProj, elem, primary, secondary);
                break;
            case core::EntityType::Vehicle:
                drawVehicleEntity(viewProj, elem, primary, secondary, scene.elapsedSec);
                break;
            case core::EntityType::Player:
                drawPlayerEntity(viewProj, elem, elem.id == scene.localPlayerId, primary, accent);
                break;
            case core::EntityType::Marker: {
                // MTA-style glowing pulsing checkpoint / cylinder marker
                const core::Vec3 mp = toGlPos(elem.position);
                const float pulse = 0.88f + 0.14f * std::sin(scene.elapsedSec * 4.0f);
                const float r = std::strtof(elem.getState("color_r", "0").c_str(), nullptr) / 255.0f;
                const float g = std::strtof(elem.getState("color_g", "229").c_str(), nullptr) / 255.0f;
                const float b = std::strtof(elem.getState("color_b", "255").c_str(), nullptr) / 255.0f;
                const float sz = std::max(0.8f, std::strtof(elem.getState("size", "1.6").c_str(), nullptr));
                drawBox(viewProj, {mp.x, mp.y + 0.45f, mp.z}, {sz * pulse, 0.90f, sz * pulse},
                        scene.elapsedSec * 0.9f, {r, g, b, 0.45f}, 0.95f);
                drawBox(viewProj, {mp.x, mp.y + 1.85f + 0.2f * std::sin(scene.elapsedSec * 3.0f), mp.z},
                        {0.35f, 0.35f, 0.35f}, scene.elapsedSec * 2.0f, {r, g, b, 0.95f}, 1.0f);
                break;
            }
            case core::EntityType::Object: {
                const core::Vec3 op = toGlPos(elem.position);
                drawBox(viewProj, {op.x, op.y + 0.6f, op.z}, {1.2f, 1.2f, 1.2f}, 0.0f, accent, 0.25f);
                break;
            }
            default:
                break;
        }

        // Pulsing 3D beacon over the active contextual interaction target!
        if (scene.connected && elem.id == scene.highlightedTargetId) {
            const core::Vec3 tp = toGlPos(elem.position);
            const float bob = 0.25f * std::sin(scene.elapsedSec * 5.0f);
            const float beaconY = (elem.type == core::EntityType::Building) ? 6.6f : 2.85f;
            drawBox(viewProj, {tp.x, tp.y + beaconY + bob, tp.z}, {0.55f, 0.55f, 0.55f},
                    scene.elapsedSec * 2.2f, primary, 1.0f);
        }
    }

    glBindVertexArray(0);
    glUseProgram(0);
}

} // namespace nexus::android_gfx
