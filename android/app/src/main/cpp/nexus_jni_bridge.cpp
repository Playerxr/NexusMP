#include <jni.h>

#include "nexus/config/json.hpp"
#include "nexus/net/game_client.hpp"
#include "nexus/server/dedicated_server.hpp"
#include "nexus_gles_renderer.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(__ANDROID__)
#include <android/log.h>
#define NEXUS_ANDROID_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "NexusMP-JNI", __VA_ARGS__)
#define NEXUS_ANDROID_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "NexusMP-JNI", __VA_ARGS__)
#else
#define NEXUS_ANDROID_LOGI(...) ((void)0)
#define NEXUS_ANDROID_LOGE(...) ((void)0)
#endif

namespace {

std::mutex gStateMutex;
std::unique_ptr<nexus::client::GameClient> gClient;
std::unique_ptr<nexus::server::DedicatedServer> gLocalServer;
nexus::android_gfx::GlesWorldRenderer gRenderer;

bool gIsLocalDemo{false};
nexus::core::Vec3 gLocalPosition{0.0f, 0.0f, 0.0f};
nexus::core::Vec3 gLocalForward{0.0f, 1.0f, 0.0f};
float gCameraYawRad{0.0f};
float gCameraPitchRad{0.34f};
float gVehicleSpeedMps{0.0f};
float gVehicleYawRad{0.0f};
nexus::core::EntityId gDrivingVehicleId{nexus::core::kInvalidEntityId};
std::string gLastSyncedPurchase{};
int gSupplyKitCount{1};
const auto gStartTime = std::chrono::steady_clock::now();

std::string jstringToStd(JNIEnv* env, jstring jstr) {
    if (!jstr) return {};
    const char* chars = env->GetStringUTFChars(jstr, nullptr);
    if (!chars) return {};
    std::string out(chars);
    env->ReleaseStringUTFChars(jstr, chars);
    return out;
}

float elapsedSeconds() {
    const auto now = std::chrono::steady_clock::now();
    return std::chrono::duration<float>(now - gStartTime).count();
}

void seedDemoCityEntities(nexus::server::DedicatedServer& srv, nexus::core::EntityId ownerPlayerId) {
    // 1. Owned patrol/interceptor vehicle (starts locked -> test unlocking, opening door, driving!)
    const auto patrol = srv.spawnWorldEntity(
        nexus::core::EntityType::Vehicle,
        "police_cruiser",
        "Interceptor V8",
        {3.6f, 2.8f, 0.0f},
        ownerPlayerId);
    srv.world().setState(patrol, "locked", "true");
    srv.world().setState(patrol, "door_open", "false");
    srv.world().setState(patrol, "engine", "off");
    srv.world().setForward(patrol, {0.0f, 1.0f, 0.0f});

    // 2. Unlocked sports coupe ready to drive immediately
    const auto coupe = srv.spawnWorldEntity(
        nexus::core::EntityType::Vehicle,
        "sports_gt",
        "Cheetah GT",
        {-3.6f, 3.4f, 0.0f},
        ownerPlayerId);
    srv.world().setState(coupe, "locked", "false");
    srv.world().setState(coupe, "door_open", "false");
    srv.world().setState(coupe, "engine", "off");
    srv.world().setForward(coupe, {0.25f, 0.96f, 0.0f});

    // 3. Interactive buildings (Shop & Bank)
    const auto shop = srv.spawnWorldEntity(
        nexus::core::EntityType::Building,
        "shop_247",
        "Supérette Ocean Drive",
        {-11.0f, 9.0f, 0.0f});
    srv.world().setState(shop, "open", "true");

    const auto bank = srv.spawnWorldEntity(
        nexus::core::EntityType::Building,
        "bank_central",
        "Banque Centrale",
        {11.5f, 9.0f, 0.0f});
    srv.world().setState(bank, "open", "true");

    // 4. Interactive NPC citizen for Roleplay actions (greet, trade, police cuff)
    const auto citizen = srv.spawnWorldEntity(
        nexus::core::EntityType::Player,
        "citizen_npc",
        "Citoyen Marc",
        {2.0f, 7.0f, 0.0f});
    srv.world().setState(citizen, "role", srv.profile().defaultRole);
    srv.world().setState(citizen, "cuffed", "false");
    srv.world().setForward(citizen, {0.0f, -1.0f, 0.0f});
}

void syncDrivingStateFromWorld() {
    if (!gClient || !gClient->isConnected()) {
        gDrivingVehicleId = nexus::core::kInvalidEntityId;
        gVehicleSpeedMps = 0.0f;
        return;
    }
    const auto* me = gClient->world().find(gClient->localPlayerId());
    if (!me) return;

    // Sync purchase count for inventory feedback
    const std::string lastBuy = me->getState("last_purchase", "");
    if (!lastBuy.empty() && lastBuy != gLastSyncedPurchase) {
        gLastSyncedPurchase = lastBuy;
        ++gSupplyKitCount;
    }

    const std::string inVehStr = me->getState("in_vehicle", "");
    if (inVehStr.empty()) {
        if (gDrivingVehicleId != nexus::core::kInvalidEntityId) {
            gDrivingVehicleId = nexus::core::kInvalidEntityId;
            gVehicleSpeedMps = 0.0f;
        }
        return;
    }

    try {
        const auto vehId = static_cast<nexus::core::EntityId>(std::stoull(inVehStr));
        if (vehId != gDrivingVehicleId) {
            gDrivingVehicleId = vehId;
            gVehicleSpeedMps = 0.0f;
            if (const auto* veh = gClient->world().find(vehId)) {
                gLocalPosition = veh->position;
                gVehicleYawRad = std::atan2(veh->forward.x, veh->forward.y);
                gCameraYawRad = gVehicleYawRad;
            }
        }
    } catch (...) {
        gDrivingVehicleId = nexus::core::kInvalidEntityId;
    }
}

nexus::android_gfx::RenderSceneSnapshot buildRenderSnapshotLocked() {
    nexus::android_gfx::RenderSceneSnapshot snap{};
    snap.elapsedSec = elapsedSeconds();
    snap.cameraYawRad = gCameraYawRad;
    snap.cameraPitchRad = gCameraPitchRad;
    snap.speedKmh = std::abs(gVehicleSpeedMps) * 3.6f;

    if (!gClient || !gClient->isConnected()) {
        snap.connected = false;
        // Showcase demo entities for background orbital city view in Hub
        nexus::core::Element b1{};
        b1.id = 10; b1.type = nexus::core::EntityType::Building; b1.tag = "shop_247";
        b1.position = {-11.0f, 9.0f, 0.0f}; b1.states["open"] = "true";
        nexus::core::Element b2{};
        b2.id = 11; b2.type = nexus::core::EntityType::Building; b2.tag = "bank_central";
        b2.position = {11.5f, 9.0f, 0.0f}; b2.states["open"] = "true";
        nexus::core::Element v1{};
        v1.id = 12; v1.type = nexus::core::EntityType::Vehicle; v1.tag = "police_cruiser";
        v1.position = {3.6f, 2.8f, 0.0f}; v1.states["engine"] = "on";
        nexus::core::Element v2{};
        v2.id = 13; v2.type = nexus::core::EntityType::Vehicle; v2.tag = "sports_gt";
        v2.position = {-3.6f, 3.4f, 0.0f}; v2.states["locked"] = "false";
        snap.elements = {b1, b2, v1, v2};
        return snap;
    }

    snap.connected = true;
    snap.localPlayerId = gClient->localPlayerId();
    snap.drivingVehicleId = gDrivingVehicleId;
    snap.focusPos = gLocalPosition;
    snap.theme = gClient->uiState().theme();
    snap.elements = gClient->world().snapshotAll();

    // Keep local player/vehicle smooth on client render even between server snapshots
    for (auto& elem : snap.elements) {
        if (elem.id == snap.localPlayerId) {
            elem.position = gLocalPosition;
            elem.forward = gLocalForward;
        }
        if (gDrivingVehicleId != nexus::core::kInvalidEntityId && elem.id == gDrivingVehicleId) {
            elem.position = gLocalPosition;
            elem.forward = {std::sin(gVehicleYawRad), std::cos(gVehicleYawRad), 0.0f};
        }
    }

    if (gDrivingVehicleId == nexus::core::kInvalidEntityId) {
        const auto candidates = gClient->scanNearbyInteractions();
        if (!candidates.empty()) {
            snap.highlightedTargetId = candidates.front().targetId;
        }
    }
    return snap;
}

std::string buildUiSnapshotJsonLocked() {
    using nexus::config::JsonValue;
    JsonValue::Object root;
    const bool connected = (gClient && gClient->isConnected());
    root["connected"] = JsonValue(connected);
    root["is_local_demo"] = JsonValue(gIsLocalDemo);

    if (!connected) {
        root["server_name"] = JsonValue(std::string("NEXUS-MP Hub"));
        return JsonValue(std::move(root)).dump();
    }

    const auto& cli = *gClient;
    root["server_name"] = JsonValue(cli.uiState().serverName());
    root["server_id"] = JsonValue(cli.activeProfile().identity.serverId);
    root["tagline"] = JsonValue(cli.activeProfile().identity.tagline);
    root["assigned_role"] = JsonValue(cli.assignedRole());
    root["speed_kmh"] = JsonValue(static_cast<double>(std::abs(gVehicleSpeedMps) * 3.6f));
    root["driving"] = JsonValue(gDrivingVehicleId != nexus::core::kInvalidEntityId);
    root["player_x"] = JsonValue(static_cast<double>(gLocalPosition.x));
    root["player_y"] = JsonValue(static_cast<double>(gLocalPosition.y));
    root["camera_yaw_rad"] = JsonValue(static_cast<double>(gCameraYawRad));

    std::string cashStr = std::to_string(cli.activeProfile().gameplay.startingCash);
    if (const auto* me = cli.world().find(cli.localPlayerId())) {
        cashStr = me->getState("cash", cashStr);
    }
    root["cash"] = JsonValue(cashStr);

    if (gDrivingVehicleId != nexus::core::kInvalidEntityId) {
        if (const auto* veh = cli.world().find(gDrivingVehicleId)) {
            root["driving_vehicle_name"] = JsonValue(veh->displayName);
        }
    }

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
    hud["speedometer"] = JsonValue(cli.uiState().hud().speedometer.enabled);
    hud["contextual_prompt"] = JsonValue(cli.uiState().hud().contextualPrompt.enabled);
    root["hud"] = JsonValue(std::move(hud));

    JsonValue::Object features;
    features["inventory"] = JsonValue(cli.uiState().features().inventory);
    features["phone"] = JsonValue(cli.uiState().features().phone);
    features["jobs_menu"] = JsonValue(cli.uiState().features().jobsMenu);
    features["vehicles_menu"] = JsonValue(cli.uiState().features().vehiclesMenu);
    features["animations_menu"] = JsonValue(cli.uiState().features().animationsMenu);
    features["player_trading"] = JsonValue(cli.uiState().features().playerTrading);
    root["features"] = JsonValue(std::move(features));

    // Top contextual candidate + all permitted actions on it
    if (gDrivingVehicleId == nexus::core::kInvalidEntityId) {
        const auto candidates = cli.scanNearbyInteractions();
        if (!candidates.empty()) {
            const auto& top = candidates.front();
            JsonValue::Object ctx;
            ctx["target_id"] = JsonValue(static_cast<double>(top.targetId));
            ctx["target_name"] = JsonValue(top.targetName);
            ctx["target_type"] = JsonValue(std::string(nexus::core::entityTypeToString(top.targetType)));
            ctx["distance_m"] = JsonValue(static_cast<double>(top.distanceMeters));
            ctx["primary_action_id"] = JsonValue(top.availableActions.front().actionId);
            ctx["primary_action_label"] = JsonValue(top.availableActions.front().label);
            ctx["action_count"] = JsonValue(static_cast<double>(top.availableActions.size()));
            root["context_target"] = JsonValue(std::move(ctx));
        }
    }

    // Active Radial Menu state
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

    // Recent notifications from server Lua responses
    JsonValue::Array notifArr;
    const auto& notifs = cli.uiState().notifications();
    const std::size_t startIdx = notifs.size() > 3 ? (notifs.size() - 3) : 0;
    for (std::size_t i = startIdx; i < notifs.size(); ++i) {
        JsonValue::Object nObj;
        nObj["title"] = JsonValue(notifs[i].title);
        nObj["message"] = JsonValue(notifs[i].message);
        nObj["style"] = JsonValue(notifs[i].feedbackStyle);
        notifArr.push_back(JsonValue(std::move(nObj)));
    }
    root["notifications"] = JsonValue(std::move(notifArr));

    // MTA In-Game Chatbox lines (from outputChatBox & player chat)
    JsonValue::Array chatArr;
    const auto& chatLines = cli.chatLog();
    const std::size_t chatStart = chatLines.size() > 7 ? (chatLines.size() - 7) : 0;
    for (std::size_t i = chatStart; i < chatLines.size(); ++i) {
        JsonValue::Object cObj;
        cObj["text"] = JsonValue(chatLines[i].text);
        cObj["r"] = JsonValue(static_cast<double>(chatLines[i].r));
        cObj["g"] = JsonValue(static_cast<double>(chatLines[i].g));
        cObj["b"] = JsonValue(static_cast<double>(chatLines[i].b));
        chatArr.push_back(JsonValue(std::move(cObj)));
    }
    root["chat"] = JsonValue(std::move(chatArr));

    // Entities for live 2D radar minimap & Garage phone app
    JsonValue::Array miniArr;
    for (const auto& e : cli.world().snapshotAll()) {
        if (e.id == cli.localPlayerId()) continue;
        JsonValue::Object eObj;
        eObj["id"] = JsonValue(static_cast<double>(e.id));
        eObj["name"] = JsonValue(e.displayName);
        eObj["type"] = JsonValue(std::string(nexus::core::entityTypeToString(e.type)));
        eObj["x"] = JsonValue(static_cast<double>(e.position.x));
        eObj["y"] = JsonValue(static_cast<double>(e.position.y));
        eObj["locked"] = JsonValue(e.getState("locked", "false") == "true");
        miniArr.push_back(JsonValue(std::move(eObj)));
    }
    root["entities"] = JsonValue(std::move(miniArr));

    // RP Phone apps configured by ServerProfile
    JsonValue::Array phoneAppsArr;
    for (const auto& app : cli.uiState().phoneApps()) {
        JsonValue::Object aObj;
        aObj["id"] = JsonValue(app.appId);
        aObj["title"] = JsonValue(app.title);
        phoneAppsArr.push_back(JsonValue(std::move(aObj)));
    }
    root["phone_apps"] = JsonValue(std::move(phoneAppsArr));

    // Inventory snapshot
    JsonValue::Array invArr;
    auto pushInv = [&](const std::string& id, const std::string& name, int qty, double kg) {
        JsonValue::Object item;
        item["id"] = JsonValue(id);
        item["name"] = JsonValue(name);
        item["qty"] = JsonValue(static_cast<double>(qty));
        item["kg"] = JsonValue(kg);
        invArr.push_back(JsonValue(std::move(item)));
    };
    pushInv("id_card", "Pièce d'identité Citoyen", 1, 0.05);
    pushInv("car_keys", "Clés Interceptor V8", 1, 0.12);
    pushInv("supply_kit", "Kit Ravitaillement", gSupplyKitCount, 0.65);
    if (cli.assignedRole() == "police" || cli.assignedRole() == "marshal") {
        pushInv("police_cuffs", "Menottes Tactiques", 1, 0.40);
        pushInv("radio_vhf", "Radio Patrouille", 1, 0.35);
    }
    root["inventory"] = JsonValue(std::move(invArr));

    return JsonValue(std::move(root)).dump();
}

} // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeInit(
    JNIEnv* env,
    jobject /*thiz*/,
    jstring resourcesPath) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    gClient = std::make_unique<nexus::client::GameClient>();
    gClient->setResourcesRoot(jstringToStd(env, resourcesPath));
    gLocalPosition = {0.0f, 0.0f, 0.0f};
    gLocalForward = {0.0f, 1.0f, 0.0f};
    gDrivingVehicleId = nexus::core::kInvalidEntityId;
    gVehicleSpeedMps = 0.0f;
    NEXUS_ANDROID_LOGI("NexusMP Native Core Engine v0.2 initialized");
}

JNIEXPORT jboolean JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeStartLocalServerAndConnect(
    JNIEnv* env,
    jobject /*thiz*/,
    jstring profilePath,
    jstring resourcesDir,
    jstring playerName,
    jstring roleToken) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    if (!gClient) {
        gClient = std::make_unique<nexus::client::GameClient>();
    }
    gClient->disconnect();
    if (gLocalServer) {
        gLocalServer->shutdown();
        gLocalServer.reset();
    }

    const std::string prof = jstringToStd(env, profilePath);
    const std::string resDir = jstringToStd(env, resourcesDir);
    const std::string name = jstringToStd(env, playerName);
    const std::string role = jstringToStd(env, roleToken);

    gLocalServer = std::make_unique<nexus::server::DedicatedServer>();
    const auto bootSt = gLocalServer->boot(prof, resDir, 0);
    if (!bootSt.ok) {
        NEXUS_ANDROID_LOGE("Embedded DedicatedServer boot failed: %s", bootSt.error.c_str());
        gLocalServer.reset();
        return JNI_FALSE;
    }

    gClient->setResourcesRoot(resDir);
    gLocalPosition = {0.0f, 0.0f, 0.0f};
    gLocalForward = {0.0f, 1.0f, 0.0f};
    gCameraYawRad = 0.0f;
    gCameraPitchRad = 0.34f;
    gDrivingVehicleId = nexus::core::kInvalidEntityId;
    gVehicleSpeedMps = 0.0f;
    gLastSyncedPurchase.clear();
    gSupplyKitCount = 1;

    const auto connSt = gClient->connectToServer("127.0.0.1", gLocalServer->boundPort(), name, role);
    if (!connSt.ok) {
        gLocalServer->shutdown();
        gLocalServer.reset();
        return JNI_FALSE;
    }

    // Pump handshake packets on localhost UDP so playerEntityId is immediately live
    for (int i = 0; i < 12 && !gClient->isConnected(); ++i) {
        gLocalServer->tick();
        gClient->tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }

    if (!gClient->isConnected()) {
        NEXUS_ANDROID_LOGE("Local handshake timed out");
        return JNI_FALSE;
    }

    seedDemoCityEntities(*gLocalServer, gClient->localPlayerId());

    // Push a tiny movement packet & broadcast initial entity world snapshot cleanly
    gClient->sendActionRequest("self.wave_anim", nexus::core::kInvalidEntityId);
    for (int i = 0; i < 8; ++i) {
        gLocalServer->tick();
        gClient->tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(3));
    }
    // Also trigger inspect on the first vehicle if needed to ensure snapshot broadcast on profiles without self.wave_anim
    if (gClient->world().size() <= 2) {
        const auto allElems = gLocalServer->world().snapshotAll();
        for (const auto& e : allElems) {
            if (e.type == nexus::core::EntityType::Vehicle) {
                gClient->sendActionRequest("vehicle.inspect", e.id);
                break;
            }
        }
        for (int i = 0; i < 8; ++i) {
            gLocalServer->tick();
            gClient->tick();
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
    }
    gClient->popLastActionResult();

    gIsLocalDemo = true;
    NEXUS_ANDROID_LOGI("Embedded server [%s] live on UDP %u",
                       gLocalServer->profile().identity.name.c_str(),
                       gLocalServer->boundPort());
    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeConnect(
    JNIEnv* env,
    jobject /*thiz*/,
    jstring host,
    jint port,
    jstring playerName,
    jstring roleToken) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    if (!gClient) return JNI_FALSE;
    if (gLocalServer) {
        gLocalServer->shutdown();
        gLocalServer.reset();
    }
    gIsLocalDemo = false;
    gLocalPosition = {0.0f, 0.0f, 0.0f};
    gDrivingVehicleId = nexus::core::kInvalidEntityId;
    gVehicleSpeedMps = 0.0f;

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
    std::lock_guard<std::mutex> lock(gStateMutex);
    if (gClient) {
        gClient->disconnect();
    }
    if (gLocalServer) {
        gLocalServer->shutdown();
        gLocalServer.reset();
    }
    gIsLocalDemo = false;
    gDrivingVehicleId = nexus::core::kInvalidEntityId;
    gVehicleSpeedMps = 0.0f;
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeTick(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jfloat dtSec,
    jfloat moveJoyX,
    jfloat moveJoyY,
    jfloat camYawRad,
    jfloat camPitchRad,
    jboolean sprint) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    if (!gClient) return;

    const float dt = std::clamp(dtSec, 0.004f, 0.08f);
    gCameraYawRad = camYawRad;
    gCameraPitchRad = std::clamp(camPitchRad, 0.14f, 1.05f);

    if (gLocalServer) {
        gLocalServer->tick();
    }

    nexus::core::Vec3 prevServerPos = gLocalPosition;
    if (gClient->isConnected()) {
        if (const auto* beforeMe = gClient->world().find(gClient->localPlayerId())) {
            prevServerPos = beforeMe->position;
        }
    }
    gClient->tick();
    if (gClient->isConnected() && gDrivingVehicleId == nexus::core::kInvalidEntityId) {
        if (const auto* afterMe = gClient->world().find(gClient->localPlayerId())) {
            // Detect authoritative server teleport (e.g. Lua /tp -> setElementPosition)
            if (afterMe->position.distanceTo(prevServerPos) > 1.2f &&
                afterMe->position.distanceTo(gLocalPosition) > 1.2f) {
                gLocalPosition = afterMe->position;
            }
        }
    }
    syncDrivingStateFromWorld();

    if (!gClient->isConnected()) return;

    if (gDrivingVehicleId != nexus::core::kInvalidEntityId) {
        // Vehicle driving simulation (joyY = gas/reverse, joyX = steer)
        const float accel = moveJoyY * 14.0f;
        if (std::abs(moveJoyY) > 0.05f) {
            gVehicleSpeedMps = std::clamp(gVehicleSpeedMps + accel * dt, -8.0f, 24.0f);
        } else {
            // Natural rolling drag
            gVehicleSpeedMps *= std::max(0.0f, 1.0f - 2.6f * dt);
            if (std::abs(gVehicleSpeedMps) < 0.08f) gVehicleSpeedMps = 0.0f;
        }

        if (std::abs(gVehicleSpeedMps) > 0.15f && std::abs(moveJoyX) > 0.04f) {
            const float dirSign = (gVehicleSpeedMps >= 0.0f) ? 1.0f : -1.0f;
            gVehicleYawRad += moveJoyX * dirSign * 2.1f * dt;
        }

        const nexus::core::Vec3 vFwd{std::sin(gVehicleYawRad), std::cos(gVehicleYawRad), 0.0f};
        gLocalPosition.x = std::clamp(gLocalPosition.x + vFwd.x * gVehicleSpeedMps * dt, -68.0f, 68.0f);
        gLocalPosition.y = std::clamp(gLocalPosition.y + vFwd.y * gVehicleSpeedMps * dt, -68.0f, 68.0f);
        gLocalForward = vFwd;

        if (gLocalServer) {
            gLocalServer->world().setPosition(gDrivingVehicleId, gLocalPosition, vFwd * gVehicleSpeedMps);
            gLocalServer->world().setForward(gDrivingVehicleId, vFwd);
            gLocalServer->world().setPosition(gClient->localPlayerId(), gLocalPosition, vFwd * gVehicleSpeedMps);
        }
        gClient->sendLocalMovement(gLocalPosition, gLocalForward, dt);
    } else {
        // On-foot camera-relative locomotion
        gVehicleSpeedMps = 0.0f;
        const float mag = std::sqrt(moveJoyX * moveJoyX + moveJoyY * moveJoyY);
        if (mag > 0.05f) {
            const float clampedMag = std::min(mag, 1.0f);
            const float nx = moveJoyX / mag;
            const float ny = moveJoyY / mag;
            const nexus::core::Vec3 camFwd{std::sin(gCameraYawRad), std::cos(gCameraYawRad), 0.0f};
            const nexus::core::Vec3 camRight{std::cos(gCameraYawRad), -std::sin(gCameraYawRad), 0.0f};
            const nexus::core::Vec3 moveDir = (camRight * nx + camFwd * ny).normalized();

            const auto& gp = gClient->activeProfile().gameplay;
            const float maxSpd = (sprint == JNI_TRUE) ? gp.maxSprintSpeedMps : gp.maxWalkSpeedMps;
            const float spd = maxSpd * clampedMag;

            gLocalPosition.x = std::clamp(gLocalPosition.x + moveDir.x * spd * dt, -68.0f, 68.0f);
            gLocalPosition.y = std::clamp(gLocalPosition.y + moveDir.y * spd * dt, -68.0f, 68.0f);
            gLocalForward = moveDir;
            gClient->sendLocalMovement(gLocalPosition, gLocalForward, dt);
        }
    }
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeExitVehicle(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    if (!gClient || !gClient->isConnected() || gDrivingVehicleId == nexus::core::kInvalidEntityId) {
        return;
    }
    const auto vehId = gDrivingVehicleId;
    const nexus::core::Vec3 leftOffset{-std::cos(gVehicleYawRad) * 2.2f, std::sin(gVehicleYawRad) * 2.2f, 0.0f};
    gLocalPosition = gLocalPosition + leftOffset;
    gDrivingVehicleId = nexus::core::kInvalidEntityId;
    gVehicleSpeedMps = 0.0f;

    if (gLocalServer) {
        gLocalServer->world().setState(gClient->localPlayerId(), "in_vehicle", "");
        gLocalServer->world().setState(gClient->localPlayerId(), "seat", "");
        gLocalServer->world().setState(vehId, "driver_id", "");
        gLocalServer->world().setPosition(gClient->localPlayerId(), gLocalPosition);
        // Trigger clean world snapshot refresh
        gClient->sendActionRequest("vehicle.inspect", vehId);
    }
    gClient->uiState().pushNotification("Véhicule", "Vous êtes descendu du véhicule", "info");
}

JNIEXPORT jboolean JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeTriggerPrimaryAction(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    if (!gClient || !gClient->isConnected()) return JNI_FALSE;
    const auto candidates = gClient->scanNearbyInteractions();
    if (candidates.empty() || candidates.front().availableActions.empty()) return JNI_FALSE;
    const auto& top = candidates.front();
    gClient->sendActionRequest(top.availableActions.front().actionId, top.targetId);
    return JNI_TRUE;
}

JNIEXPORT jboolean JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeOpenContextualRadial(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    std::lock_guard<std::mutex> lock(gStateMutex);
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
    std::lock_guard<std::mutex> lock(gStateMutex);
    if (!gClient) return -1;
    return static_cast<jint>(gClient->radialMenu().updateTouchVector(dxNorm, dyNorm));
}

JNIEXPORT jboolean JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeCommitRadialTouch(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    if (!gClient) return JNI_FALSE;
    const auto res = gClient->radialMenu().commitSelection(
        gClient->world(), gClient->permissions(), gClient->interactions(), gClient->eventBus());
    return res.ok ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeCloseRadial(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    if (gClient) {
        gClient->radialMenu().close();
    }
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeSendChatOrCommand(
    JNIEnv* env,
    jobject /*thiz*/,
    jstring text) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    if (!gClient || !gClient->isConnected()) return;
    gClient->sendChatOrCommand(jstringToStd(env, text));
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeTriggerServerEvent(
    JNIEnv* env,
    jobject /*thiz*/,
    jstring eventName,
    jstring arg) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    if (!gClient || !gClient->isConnected()) return;
    gClient->triggerServerEvent(jstringToStd(env, eventName), jstringToStd(env, arg));
}

JNIEXPORT jstring JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeGetUiSnapshotJson(
    JNIEnv* env,
    jobject /*thiz*/) {
    std::lock_guard<std::mutex> lock(gStateMutex);
    const std::string json = buildUiSnapshotJsonLocked();
    return env->NewStringUTF(json.c_str());
}

// --- OpenGL ES 3.2 Native Render Thread Hooks ---

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeGlesInit(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    gRenderer.init();
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeGlesResize(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jint width,
    jint height) {
    gRenderer.resize(static_cast<int>(width), static_cast<int>(height));
}

JNIEXPORT void JNICALL
Java_com_nexusmp_client_bridge_NexusNativeBridge_nativeGlesRenderFrame(
    JNIEnv* /*env*/,
    jobject /*thiz*/) {
    nexus::android_gfx::RenderSceneSnapshot snap{};
    {
        std::lock_guard<std::mutex> lock(gStateMutex);
        snap = buildRenderSnapshotLocked();
    }
    gRenderer.render(snap);
}

} // extern "C"
