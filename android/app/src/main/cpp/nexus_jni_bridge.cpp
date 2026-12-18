#include <jni.h>

#include "nexus/config/json.hpp"
#include "nexus/net/game_client.hpp"

#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

#if defined(__ANDROID__)
#include <android/log.h>
#define NEXUS_ANDROID_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "NexusMP-JNI", __VA_ARGS__)
#else
#define NEXUS_ANDROID_LOGI(...) ((void)0)
#endif

namespace {

std::mutex gClientMutex;
std::unique_ptr<nexus::client::GameClient> gClient;
nexus::core::Vec3 gLocalPosition{0.0f, 0.0f, 0.0f};
nexus::core::Vec3 gLocalForward{0.0f, 1.0f, 0.0f};

std::string jstringToStd(JNIEnv* env, jstring jstr) {
    if (!jstr) return {};
    const char* chars = env->GetStringUTFChars(jstr, nullptr);
    if (!chars) return {};
    std::string out(chars);
    env->ReleaseStringUTFChars(jstr, chars);
    return out;
}

std::string buildUiSnapshotJson(const nexus::client::GameClient& cli) {
    using nexus::config::JsonValue;
    JsonValue::Object root;
    root["connected"] = JsonValue(cli.isConnected());
    root["server_name"] = JsonValue(cli.uiState().serverName());
    root["assigned_role"] = JsonValue(cli.assignedRole());

    JsonValue::Object theme;
    theme["primary"] = JsonValue(cli.uiState().theme().primaryColor);
    theme["secondary"] = JsonValue(cli.uiState().theme().secondaryColor);
    theme["accent"] = JsonValue(cli.uiState().theme().accentColor);
    theme["surface"] = JsonValue(cli.uiState().theme().surfaceColor);
    theme["corner_radius_dp"] = JsonValue(static_cast<double>(cli.uiState().theme().cornerRadiusDp));
    root["theme"] = JsonValue(std::move(theme));

    JsonValue::Object hud;
    hud["minimap"] = JsonValue(cli.uiState().hud().minimap.enabled);
    hud["status_bars"] = JsonValue(cli.uiState().hud().statusBars.enabled);
    hud["economy"] = JsonValue(cli.uiState().hud().economy.enabled);
    hud["contextual_prompt"] = JsonValue(cli.uiState().hud().contextualPrompt.enabled);
    root["hud"] = JsonValue(std::move(hud));

    // Top contextual candidate for mobile touch prompt
    const auto candidates = cli.scanNearbyInteractions();
    if (!candidates.empty()) {
        const auto& top = candidates.front();
        JsonValue::Object ctx;
        ctx["target_id"] = JsonValue(static_cast<double>(top.targetId));
        ctx["target_name"] = JsonValue(top.targetName);
        ctx["distance_m"] = JsonValue(static_cast<double>(top.distanceMeters));
        ctx["primary_action_id"] = JsonValue(top.availableActions.front().actionId);
        ctx["primary_action_label"] = JsonValue(top.availableActions.front().label);
        ctx["action_count"] = JsonValue(static_cast<double>(top.availableActions.size()));
        root["context_target"] = JsonValue(std::move(ctx));
    }

    // Active Radial Menu state for GPU/Compose touch wheel rendering
    JsonValue::Object radial;
    radial["open"] = JsonValue(cli.radialMenu().isOpen());
    radial["title"] = JsonValue(cli.radialMenu().activeMenuTitle());
    radial["highlighted_index"] = JsonValue(static_cast<double>(cli.radialMenu().highlightedIndex()));
    radial["deadzone_ratio"] = JsonValue(static_cast<double>(cli.radialMenu().deadzoneRatio()));
    JsonValue::Array slicesArr;
    for (const auto& s : cli.radialMenu().activeSlices()) {
        JsonValue::Object sObj;
        sObj["id"] = JsonValue(s.id);
        sObj["label"] = JsonValue(s.label);
        sObj["icon"] = JsonValue(s.icon);
        sObj["accent_color"] = JsonValue(s.accentColor);
        sObj["enabled"] = JsonValue(s.enabled);
        sObj["is_submenu"] = JsonValue(s.isSubmenu);
        sObj["start_deg"] = JsonValue(static_cast<double>(s.startAngleDeg));
        sObj["end_deg"] = JsonValue(static_cast<double>(s.endAngleDeg));
        slicesArr.push_back(JsonValue(std::move(sObj)));
    }
    radial["slices"] = JsonValue(std::move(slicesArr));
    root["radial"] = JsonValue(std::move(radial));

    return JsonValue(std::move(root)).dump();
}

} // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeInit(
    JNIEnv* env,
    jobject /*thiz*/,
    jstring resourcesPath) {
    std::lock_guard<std::mutex> lock(gClientMutex);
    gClient = std::make_unique<nexus::client::GameClient>();
    gClient->setResourcesRoot(jstringToStd(env, resourcesPath));
    NEXUS_ANDROID_LOGI("NexusMP Native Core Engine initialized");
}

JNIEXPORT jboolean JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeConnect(
    JNIEnv* env,
    jobject /*thiz*/,
    jstring host,
    jint port,
    jstring playerName,
    jstring roleToken) {
    std::lock_guard<std::mutex> lock(gClientMutex);
    if (!gClient) return JNI_FALSE;
    const auto st = gClient->connectToServer(
        jstringToStd(env, host),
        static_cast<std::uint16_t>(port),
        jstringToStd(env, playerName),
        jstringToStd(env, roleToken));
    return st.ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeDisconnect(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    std::lock_guard<std::mutex> lock(gClientMutex);
    if (gClient) {
        gClient->disconnect();
    }
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeTick(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jfloat dtSec,
    jfloat moveJoyX,
    jfloat moveJoyY,
    jfloat camYawRad) {
    std::lock_guard<std::mutex> lock(gClientMutex);
    if (!gClient) return;
    gClient->tick();

    if (gClient->isConnected()) {
        gLocalForward = {std::sin(camYawRad), std::cos(camYawRad), 0.0f};
        const float speed = gClient->activeProfile().gameplay.maxWalkSpeedMps;
        if (std::abs(moveJoyX) > 0.01f || std::abs(moveJoyY) > 0.01f) {
            gLocalPosition.x += moveJoyX * speed * dtSec;
            gLocalPosition.y += moveJoyY * speed * dtSec;
            gClient->sendLocalMovement(gLocalPosition, gLocalForward, dtSec);
        }
    }
}

JNIEXPORT jboolean JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeOpenContextualRadial(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    std::lock_guard<std::mutex> lock(gClientMutex);
    if (!gClient || !gClient->isConnected()) return JNI_FALSE;
    const auto candidates = gClient->scanNearbyInteractions();
    if (!candidates.empty()) {
        const bool ok = gClient->radialMenu().openContextualMenu(
            gClient->localPlayerId(), candidates.front(), gClient->uiState().theme());
        return ok ? JNI_TRUE : JNI_FALSE;
    }
    const bool ok = gClient->radialMenu().openNamedMenu(
        "quick_hub",
        gClient->localPlayerId(),
        nexus::core::kInvalidEntityId,
        gClient->world(),
        gClient->permissions(),
        gClient->interactions());
    return ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jint JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeUpdateRadialTouch(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jfloat dxNorm,
    jfloat dyNorm) {
    std::lock_guard<std::mutex> lock(gClientMutex);
    if (!gClient) return -1;
    return static_cast<jint>(gClient->radialMenu().updateTouchVector(dxNorm, dyNorm));
}

JNIEXPORT jboolean JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeCommitRadialTouch(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    std::lock_guard<std::mutex> lock(gClientMutex);
    if (!gClient) return JNI_FALSE;
    const auto res = gClient->radialMenu().commitSelection(
        gClient->world(), gClient->permissions(), gClient->interactions(), gClient->eventBus());
    return res.ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT jstring JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeGetUiSnapshotJson(
    JNIEnv* env,
    jobject /*thiz*/) {
    std::lock_guard<std::mutex> lock(gClientMutex);
    if (!gClient) {
        return env->NewStringUTF("{\"connected\":false}");
    }
    const std::string json = buildUiSnapshotJson(*gClient);
    return env->NewStringUTF(json.c_str());
}

} // extern "C"
