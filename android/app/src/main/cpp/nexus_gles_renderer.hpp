#pragma once

#include "nexus/config/server_profile.hpp"
#include "nexus/core/element_tree.hpp"
#include "nexus/core/types.hpp"
#include "nexus/render/math3d.hpp"

#include <GLES3/gl3.h>
#include <cstdint>
#include <vector>

namespace nexus::android_gfx {

struct RenderSceneSnapshot {
    bool connected{false};
    core::EntityId localPlayerId{core::kInvalidEntityId};
    core::EntityId drivingVehicleId{core::kInvalidEntityId};
    core::EntityId highlightedTargetId{core::kInvalidEntityId};
    core::Vec3 focusPos{0.0f, 0.0f, 0.0f};
    float cameraYawRad{0.0f};
    float cameraPitchRad{0.34f};
    float speedKmh{0.0f};
    float elapsedSec{0.0f};
    config::ThemeConfig theme{};
    std::vector<core::Element> elements{};
};

/**
 * Hardware-accelerated OpenGL ES 3.2 3D World Renderer for Android NDK.
 * Renders the open-world city, live synchronized ElementTree entities (vehicles, buildings,
 * players), contextual target highlight beacons, and profile-tinted atmosphere at 60 FPS.
 */
class GlesWorldRenderer {
public:
    GlesWorldRenderer() = default;
    ~GlesWorldRenderer();

    bool init();
    void resize(int width, int height);
    void release();
    void render(const RenderSceneSnapshot& scene);

private:
    static GLuint compileShader(GLenum type, const char* source);
    void buildUnitCubeVao();
    void drawBox(
        const render::Mat4& viewProj,
        const core::Vec3& glPos,
        const core::Vec3& scale,
        float rotYRad,
        const render::ColorRGBA& color,
        float emissive = 0.0f);

    void drawCityEnvironment(
        const render::Mat4& viewProj,
        const render::ColorRGBA& primary,
        const render::ColorRGBA& secondary,
        const render::ColorRGBA& accent);

    void drawBuildingEntity(
        const render::Mat4& viewProj,
        const core::Element& elem,
        const render::ColorRGBA& primary,
        const render::ColorRGBA& secondary);

    void drawVehicleEntity(
        const render::Mat4& viewProj,
        const core::Element& elem,
        const render::ColorRGBA& primary,
        const render::ColorRGBA& secondary,
        float elapsedSec);

    void drawPlayerEntity(
        const render::Mat4& viewProj,
        const core::Element& elem,
        bool isLocal,
        const render::ColorRGBA& primary,
        const render::ColorRGBA& accent);

    GLuint program_{0};
    GLuint cubeVao_{0};
    GLuint cubeVbo_{0};
    GLint locMvp_{-1};
    GLint locModel_{-1};
    GLint locColor_{-1};
    GLint locEmissive_{-1};
    GLint locFogColor_{-1};
    GLint locCamPos_{-1};
    int viewportWidth_{1280};
    int viewportHeight_{720};
    bool initialized_{false};
};

} // namespace nexus::android_gfx
