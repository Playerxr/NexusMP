/*****************************************************************************
 *  libmta_android_core.so — Moteur de rendu OpenGL ES 3.0 RenderWare réel
 *  Rend uniquement les véritables maillages .dff et textures .dxt/.txd
 *  streamés depuis les fichiers légaux GTA:SA extraits par l'utilisateur.
 *  Zéro géométrie cubique fictive / zéro ressource propriétaire embarquée.
 *  Licence : GNU GPLv3
 *****************************************************************************/
#pragma once

#include "mta_port/rw_world_streamer.hpp"

#include <GLES3/gl3.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace mta_port::android_gl {

// Entité dynamique synchronisée depuis mta-server64 (véhicule, joueur distant, ped, objet)
struct DynamicRenderEntity {
    uint32_t elementId{0};
    uint16_t modelId{0};
    uint8_t entityType{0};  // 1=PLAYER, 2=VEHICLE, 3=OBJECT, 14=PED, 23=BUILDING
    float x{0.0f}, y{0.0f}, z{0.0f};
    float rotDegX{0.0f}, rotDegY{0.0f}, rotDegZ{0.0f};
    float tintR{1.0f}, tintG{1.0f}, tintB{1.0f};
};

class RwGlesWorldRenderer {
public:
    RwGlesWorldRenderer() = default;
    ~RwGlesWorldRenderer();

    RwGlesWorldRenderer(const RwGlesWorldRenderer&) = delete;
    RwGlesWorldRenderer& operator=(const RwGlesWorldRenderer&) = delete;

    // Monte / démonte un dossier légal GTA:SA extrait sur l'appareil Android
    bool mountUserDataDir(const std::string& userDir);
    void unmount();

    // Cycle de vie GLSurfaceView.Renderer (thread GL)
    void onSurfaceCreated();
    void onSurfaceChanged(int width, int height);
    void onDrawFrame();
    void releaseGlResources();

    // Contrôles tactiles (joystick déplacement + drag caméra + saut/sprint/mode/skin)
    void setMoveInput(float strafeX, float forwardY, float verticalZ);
    void addLookDelta(float deltaYawDeg, float deltaPitchDeg);
    void teleportTo(float x, float y, float z, float yawDeg = 0.0f);
    void setControlMode(bool thirdPerson);
    void setSprinting(bool sprinting);
    void triggerJump();
    void setPlayerSkin(const std::string& skinNameLower);

    // Entités dynamiques temps réel issues de MtaClientSession (véhicules, joueurs distants, objets)
    void setDynamicEntities(std::vector<DynamicRenderEntity> entities);

    // Télémétrie JSON (zone San Andreas, caméra, stats streaming GPU/RenderWare)
    std::string buildRendererSnapshotJson() const;

    // Position et orientation courantes (du personnage en mode 3P, ou de la caméra en mode libre)
    void getCameraPosition(float& outX, float& outY, float& outZ) const;
    void getCameraState(float& outX, float& outY, float& outZ, float& outYawDeg, float& outPitchDeg) const;
    void getPlayerWorldState(float& outX, float& outY, float& outZ, float& outHeadingDeg, float& outPitchDeg) const;

private:
    struct GpuSubMesh {
        GLuint ibo{0};
        GLsizei indexCount{0};
        std::string textureNameLower;
        float diffuse[4]{1.0f, 1.0f, 1.0f, 1.0f};
    };

    struct GpuMesh {
        GLuint vbo{0};
        std::vector<GpuSubMesh> subMeshes;
        float boundCenter[3]{0.0f, 0.0f, 0.0f};
        float boundRadius{12.0f};
        uint64_t lastUsedFrame{0};
        bool valid{false};
    };

    struct GpuTexture {
        GLuint id{0};
        uint64_t lastUsedFrame{0};
        bool hasAlpha{false};
    };

    bool initShaders();
    void ensureFallbackWhiteTexture();
    GpuMesh* getOrUploadGpuMesh(const std::string& modelNameLower, int& uploadBudget);
    GpuTexture getOrUploadGpuTexture(
        const std::string& texNameLower,
        const std::string& txdHintLower,
        int& texBudget);
    void refreshVisibleInstancesIfNeeded();

    mutable std::mutex m_stateMutex;
    mta_port::rw::RwWorldStreamer m_streamer;

    // État personnage jouable 3e personne (démarre sur Grove Street, Ganton, Los Santos)
    bool m_thirdPersonMode{true};
    std::string m_playerSkinLower{"fam1"};
    float m_playerX{2489.0f};
    float m_playerY{-1668.0f};
    float m_playerZ{12.8f};
    float m_playerVelZ{0.0f};
    float m_playerHeadingDeg{180.0f};
    bool m_isGrounded{false};
    bool m_needsGroundSnap{true};
    bool m_isSprinting{false};
    float m_jumpBufferSec{0.0f};
    float m_coyoteTimerSec{0.0f};
    float m_airTimeSec{0.0f};
    float m_landAnimTimerSec{0.0f};
    float m_lastSafeX{2489.0f};
    float m_lastSafeY{-1668.0f};
    float m_lastSafeZ{12.8f};
    bool m_hasLastSafe{false};
    uint64_t m_teleportEpoch{0};
    float m_animTimeSec{0.0f};
    std::string m_activeAnimName{"idle_stance"};

    // État caméra (orbite derrière le personnage en 3P + Spring Arm anti-obstacle, ou caméra libre)
    float m_camX{2493.0f};
    float m_camY{-1668.0f};
    float m_camZ{14.8f};
    float m_yawDeg{180.0f};
    float m_pitchDeg{-12.0f};
    float m_camSpringDist{3.85f};
    float m_camPivotZ{14.3f};
    bool m_camSpringBlocked{false};
    float m_moveStrafe{0.0f};
    float m_moveForward{0.0f};
    float m_moveVertical{0.0f};

    // État streaming spatial
    float m_lastQueryX{1e9f};
    float m_lastQueryY{1e9f};
    float m_lastQueryZ{1e9f};
    bool m_forceRequery{true};
    std::vector<mta_port::rw::RwMapInstance> m_visibleInstances;
    std::vector<DynamicRenderEntity> m_dynamicEntities;

    // État GLES 3.0 (accédé uniquement depuis le thread GL)
    int m_viewportW{1280};
    int m_viewportH{720};
    GLuint m_program{0};
    GLint m_uMvpLoc{-1};
    GLint m_uModelLoc{-1};
    GLint m_uDiffuseLoc{-1};
    GLint m_uTexLoc{-1};
    GLint m_uCamPosLoc{-1};
    GLint m_uAlphaTestLoc{-1};
    GLuint m_whiteTex{0};
    GLuint m_playerSkinnedVbo{0};
    std::size_t m_playerSkinnedVboCap{0};
    std::vector<mta_port::rw::RwVertex> m_playerSkinnedVerts;
    bool m_glInitialized{false};
    bool m_pendingGlReset{false};

    std::unordered_map<std::string, GpuMesh> m_gpuMeshes;
    std::unordered_map<std::string, GpuTexture> m_gpuTextures;

    // Statistiques frame courante & mesure FPS réelle (fenêtre glissante 60 frames)
    uint64_t m_frameCounter{0};
    uint32_t m_lastDrawCalls{0};
    uint32_t m_lastTrianglesRendered{0};
    uint32_t m_lastInstancesVisible{0};
    uint32_t m_lastInstancesCulled{0};
    uint32_t m_lastDynamicRendered{0};
    double m_lastFrameTimeSec{0.0};
    std::array<float, 60> m_frameTimesMs{};
    std::size_t m_frameTimeCount{0};
    std::size_t m_frameTimeHead{0};
    float m_measuredFps{0.0f};
    float m_avgFrameMs{0.0f};
    float m_p95FrameMs{0.0f};
};

}  // namespace mta_port::android_gl
