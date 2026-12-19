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

#include <mutex>
#include <sstream>
#include <string>

#if defined(__ANDROID__)
#include <android/log.h>
#define MTA_ANDROID_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "MTA-Android-Core", __VA_ARGS__)
#else
#define MTA_ANDROID_LOGI(...) ((void)0)
#endif

namespace {

std::mutex gMtaMutex;
mta_port::game_android::MtaAndroidGameBackend gGameBackend;
mta_port::client_logic::MtaClientSession gMtaSession;
mta_port::android_gl::RwGlesWorldRenderer gRwRenderer;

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
