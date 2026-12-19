/*****************************************************************************
 *  libmta_android_core.so — Pont JNI Android vers le véritable code source
 *  upstream/mtasa-blue compilé nativement pour arm64-v8a et x86_64 (GPLv3).
 *****************************************************************************/
#include <jni.h>

#include "mta_port/android_game_backend.hpp"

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
CZoneNames gZoneNames;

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
    const char* zone = gZoneNames.GetZoneName(pos);
    const char* city = gZoneNames.GetCityName(pos);
    std::string label = std::string(zone ? zone : "Unknown") + " (" + (city ? city : "Unknown") + ")";
    return env->NewStringUTF(label.c_str());
}

}  // extern "C"
