/*****************************************************************************
 *  libmta_android_core.so — Pont JNI Android vers le véritable code source
 *  upstream/mtasa-blue compilé nativement pour arm64-v8a et x86_64 (GPLv3) :
 *    - Diagnostics CGame / Shared/XML / Lua 5.1.5 / CZoneNames / SyncStructures
 *    - Session réseau protocole réel MTA:SA (MtaClientSession / CEvents / CElementIDs)
 *****************************************************************************/
#include <jni.h>

#include "mta_port/android_game_backend.hpp"
#include "mta_port/mta_client_session.hpp"

#include <CVector.h>
#include <CZoneNames.h>

#include <mutex>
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

std::string jstringToStd(JNIEnv* env, jstring jstr) {
    if (!jstr) return {};
    const char* chars = env->GetStringUTFChars(jstr, nullptr);
    if (!chars) return {};
    std::string out(chars);
    env->ReleaseStringUTFChars(jstr, chars);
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

}  // extern "C"
