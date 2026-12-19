/*****************************************************************************
 *  libmta_android_core.so — Pont JNI Android vers le véritable code source
 *  upstream/mtasa-blue compilé nativement pour arm64-v8a et x86_64 (GPLv3) :
 *    - Diagnostics CGame / Shared/XML / Lua 5.1.5 / CZoneNames / SyncStructures
 *    - Session réseau protocole réel MTA:SA (MtaClientSession / CEvents / CElementIDs)
 *    - Moteur RenderWare open-source OpenGL ES 3.0 (IMG v2, IDE, IPL, DFF, TexDB)
 *****************************************************************************/
#include <jni.h>

#include "mta_port/android_game_backend.hpp"
#include "mta_port/mta_client_session.hpp"
#include "rw_gles_world_renderer.hpp"

#include <CVector.h>
#include <CZoneNames.h>

#include <chrono>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#if defined(__ANDROID__)
#include <android/log.h>
#define MTA_ANDROID_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "MTA-Android-Core", __VA_ARGS__)
#else
#define MTA_ANDROID_LOGI(...) ((void)0)
#endif

namespace {

std::mutex gMtaMutex;
mta_port::game_android::MtaAndroidGameBackend gGameBackend;
// Construction paresseuse : CZoneNames dépend de tables statiques d'une autre unité de
// compilation (static init order fiasco -> "Unknown • Unknown" observé sur téléphone).
mta_port::client_logic::MtaClientSession& mtaSessionInstance() {
    static mta_port::client_logic::MtaClientSession session;
    return session;
}
#define gMtaSession (mtaSessionInstance())
mta_port::android_gl::RwGlesWorldRenderer gRwRenderer;
std::chrono::steady_clock::time_point gLastPureSyncSent{};
constexpr float kDegToRad = 3.14159265f / 180.0f;

std::string jstringToStd(JNIEnv* env, jstring jstr) {
    if (!jstr) return {};
    const char* chars = env->GetStringUTFChars(jstr, nullptr);
    if (!chars) return {};
    std::string out(chars);
    env->ReleaseStringUTFChars(jstr, chars);
    return out;
}

std::string escapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (static_cast<unsigned char>(c) >= 0x20u) out += c;
    }
    return out;
}

}  // namespace

extern "C" {

JNIEXPORT jstring JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeGetMtaPortDiagnosticsJson(
    JNIEnv* env,
    jobject /*thiz*/,
    jstring userGameDataPath) {
    std::lock_guard<std::mutex> lock(gMtaMutex);
    const std::string dataPath = jstringToStd(env, userGameDataPath);
    const std::string json = gGameBackend.buildDiagnosticsJson(dataPath);
    MTA_ANDROID_LOGI("MTA-Android diagnostics computed (%zu bytes)", json.size());
    return env->NewStringUTF(json.c_str());
}

JNIEXPORT jstring JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeLookupSanAndreasZone(
    JNIEnv* env,
    jobject /*thiz*/,
    jfloat x,
    jfloat y,
    jfloat z) {
    std::lock_guard<std::mutex> lock(gMtaMutex);
    const CVector pos(static_cast<float>(x), static_cast<float>(y), static_cast<float>(z));
    const char* zone = gMtaSession.zones().GetZoneName(pos);
    const char* city = gMtaSession.zones().GetCityName(pos);
    std::string label = std::string(zone ? zone : "Unknown") + " (" + (city ? city : "Unknown") + ")";
    return env->NewStringUTF(label.c_str());
}

JNIEXPORT jboolean JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeMtaConnect(
    JNIEnv* env,
    jobject /*thiz*/,
    jstring host,
    jint port,
    jstring nick,
    jstring password) {
    std::lock_guard<std::mutex> lock(gMtaMutex);
    const std::string h = jstringToStd(env, host);
    const std::string n = jstringToStd(env, nick);
    const std::string p = jstringToStd(env, password);
    const bool ok = gMtaSession.connect(h, static_cast<unsigned short>(port), n, p);
    MTA_ANDROID_LOGI("MTA real protocol connect %s:%d -> %s", h.c_str(), static_cast<int>(port), ok ? "OK" : "FAIL");
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeMtaDisconnect(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    std::lock_guard<std::mutex> lock(gMtaMutex);
    gMtaSession.disconnect();
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeMtaPulse(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    std::lock_guard<std::mutex> lock(gMtaMutex);
    gMtaSession.pulse();
}

JNIEXPORT jboolean JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeMtaSendCommand(
    JNIEnv* env,
    jobject /*thiz*/,
    jstring cmd) {
    std::lock_guard<std::mutex> lock(gMtaMutex);
    const bool ok = gMtaSession.sendCommand(jstringToStd(env, cmd));
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeMtaSendChatMessage(
    JNIEnv* env,
    jobject /*thiz*/,
    jstring message) {
    std::lock_guard<std::mutex> lock(gMtaMutex);
    const bool ok = gMtaSession.sendChatMessage(jstringToStd(env, message));
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jboolean JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeMtaSendServerEvent(
    JNIEnv* env,
    jobject /*thiz*/,
    jstring eventName,
    jlong sourceElementId,
    jstring arg1,
    jstring arg2) {
    std::lock_guard<std::mutex> lock(gMtaMutex);
    const std::string ev = jstringToStd(env, eventName);
    const std::string a1 = jstringToStd(env, arg1);
    const std::string a2 = jstringToStd(env, arg2);
    std::vector<std::string> args;
    if (!a1.empty()) args.push_back(a1);
    if (!a2.empty()) args.push_back(a2);
    const ElementID srcId = (sourceElementId >= 0)
        ? ElementID(static_cast<unsigned int>(sourceElementId))
        : ElementID(INVALID_ELEMENT_ID);
    const bool ok = gMtaSession.sendServerEvent(ev, srcId, args);
    return ok ? JNI_TRUE : JNI_FALSE;
}

// Étape de synchronisation monde 3D <-> session MTA:SA temps réel (~15-20 Hz) :
//   1. Pulse réseau MTA (PACKET_ID_ENTITY_ADD/REMOVE, PURESYNC, SPAWN, LUA_EVENT, CHAT)
//   2. Téléporte la caméra sur le point de spawn serveur si PACKET_ID_PLAYER_SPAWN reçu
//   3. Envoie les entités dynamiques (véhicules/joueurs/objets) au moteur GLES 3.0
//   4. Envoie PACKET_ID_PLAYER_PURESYNC toutes les ~100 ms avec la position caméra actuelle
JNIEXPORT jstring JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeMtaSyncWorldStep(
    JNIEnv* env,
    jobject /*thiz*/) {
    float px = 0.0f, py = 0.0f, pz = 0.0f, headingDeg = 0.0f, pitchDeg = 0.0f;
    gRwRenderer.getPlayerWorldState(px, py, pz, headingDeg, pitchDeg);

    mta_port::client_logic::PendingSpawnPoint spawn{};
    std::vector<mta_port::android_gl::DynamicRenderEntity> dynList;
    std::string snapshotJson;

    {
        std::lock_guard<std::mutex> lock(gMtaMutex);
        gMtaSession.pulse();
        spawn = gMtaSession.consumePendingSpawnPoint();

        const auto synced = gMtaSession.syncedWorldEntities();
        dynList.reserve(synced.size());
        for (const auto& e : synced) {
            if (e.isLocalPlayer) continue;
            mta_port::android_gl::DynamicRenderEntity d{};
            d.elementId = e.elementId;
            d.modelId = e.modelId;
            d.entityType = static_cast<uint8_t>(e.type);
            d.x = e.x;
            d.y = e.y;
            d.z = e.z;
            d.rotDegX = e.rotX;
            d.rotDegY = e.rotY;
            d.rotDegZ = e.rotZ;
            d.tintR = static_cast<float>(e.colorR) / 255.0f;
            d.tintG = static_cast<float>(e.colorG) / 255.0f;
            d.tintB = static_cast<float>(e.colorB) / 255.0f;
            dynList.push_back(d);
        }

        if (gMtaSession.status() == mta_port::client_logic::MtaSessionStatus::JOINED) {
            const auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration_cast<std::chrono::milliseconds>(now - gLastPureSyncSent).count() >= 100) {
                gLastPureSyncSent = now;
                const float headingRad = headingDeg * kDegToRad;
                const float pitchRad = pitchDeg * kDegToRad;
                gMtaSession.sendPlayerPureSync(
                    px, py, pz,
                    headingRad,
                    0.0f, 0.0f, 0.0f,
                    headingRad, pitchRad,
                    100.0f, 0.0f);
            }
        }

        snapshotJson = gMtaSession.buildSessionSnapshotJson();
    }

    if (spawn.valid) {
        gRwRenderer.teleportTo(spawn.x, spawn.y, spawn.z + 1.6f, spawn.rotDeg);
    }
    gRwRenderer.setDynamicEntities(std::move(dynList));

    return env->NewStringUTF(snapshotJson.c_str());
}

JNIEXPORT jstring JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeMtaGetSessionSnapshotJson(
    JNIEnv* env,
    jobject /*thiz*/) {
    std::lock_guard<std::mutex> lock(gMtaMutex);
    const std::string json = gMtaSession.buildSessionSnapshotJson();
    return env->NewStringUTF(json.c_str());
}

// =============================================================================
// Pont JNI RenderWare Open-Source OpenGL ES 3.0 (IMG/IDE/IPL/DFF/TexDB)
// =============================================================================

JNIEXPORT jboolean JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeRwMountUserData(
    JNIEnv* env,
    jobject /*thiz*/,
    jstring userDataDir) {
    const std::string dir = jstringToStd(env, userDataDir);
    const bool ok = gRwRenderer.mountUserDataDir(dir);
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeRwUnmount(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    gRwRenderer.unmount();
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeRwOnSurfaceCreated(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    gRwRenderer.onSurfaceCreated();
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeRwOnSurfaceChanged(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jint width,
    jint height) {
    gRwRenderer.onSurfaceChanged(static_cast<int>(width), static_cast<int>(height));
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeRwOnDrawFrame(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    gRwRenderer.onDrawFrame();
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeRwReleaseGl(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    gRwRenderer.releaseGlResources();
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeRwSetMoveInput(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jfloat strafeX,
    jfloat forwardY,
    jfloat verticalZ) {
    gRwRenderer.setMoveInput(
        static_cast<float>(strafeX),
        static_cast<float>(forwardY),
        static_cast<float>(verticalZ));
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeRwAddLookDelta(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jfloat deltaYawDeg,
    jfloat deltaPitchDeg) {
    gRwRenderer.addLookDelta(
        static_cast<float>(deltaYawDeg),
        static_cast<float>(deltaPitchDeg));
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeRwTeleport(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jfloat x,
    jfloat y,
    jfloat z,
    jfloat yawDeg) {
    gRwRenderer.teleportTo(
        static_cast<float>(x),
        static_cast<float>(y),
        static_cast<float>(z),
        static_cast<float>(yawDeg));
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeRwSetControlMode(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jboolean thirdPerson) {
    gRwRenderer.setControlMode(thirdPerson == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeRwSetSprint(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jboolean sprinting) {
    gRwRenderer.setSprinting(sprinting == JNI_TRUE);
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeRwTriggerJump(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    gRwRenderer.triggerJump();
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeRwSetPlayerSkin(
    JNIEnv* env,
    jobject /*thiz*/,
    jstring skinName) {
    gRwRenderer.setPlayerSkin(jstringToStd(env, skinName));
}

JNIEXPORT jstring JNICALL
Java_com_nexusmp_client_bridge_MtaNativeBridge_nativeRwGetStatsJson(
    JNIEnv* env,
    jobject /*thiz*/) {
    float cx = 0.0f, cy = 0.0f, cz = 0.0f;
    gRwRenderer.getCameraPosition(cx, cy, cz);
    std::string zoneName = "San Andreas";
    std::string cityName = "San Andreas";
    {
        std::lock_guard<std::mutex> lock(gMtaMutex);
        const CVector pos(cx, cy, cz);
        if (const char* z = gMtaSession.zones().GetZoneName(pos)) zoneName = z;
        if (const char* c = gMtaSession.zones().GetCityName(pos)) cityName = c;
    }

    const std::string rwSnap = gRwRenderer.buildRendererSnapshotJson();
    std::ostringstream os;
    os << "{\"zone_name\":\"" << escapeJson(zoneName)
       << "\",\"city_name\":\"" << escapeJson(cityName)
       << "\",\"renderer\":" << rwSnap << "}";
    return env->NewStringUTF(os.str().c_str());
}

}  // extern "C"
