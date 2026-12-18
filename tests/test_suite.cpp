#include "nexus/config/json.hpp"
#include "nexus/config/server_profile.hpp"
#include "nexus/core/bitstream.hpp"
#include "nexus/core/element_tree.hpp"
#include "nexus/core/event_bus.hpp"
#include "nexus/core/interaction_engine.hpp"
#include "nexus/core/logger.hpp"
#include "nexus/core/permissions.hpp"
#include "nexus/core/sha256.hpp"
#include "nexus/net/game_client.hpp"
#include "nexus/scripting/resource_manager.hpp"
#include "nexus/scripting/script_runtime.hpp"
#include "nexus/server/dedicated_server.hpp"
#include "nexus/ui/radial_menu.hpp"

#include <chrono>
#include <cmath>
#include <iostream>
#include <string>
#include <thread>

namespace {

int gPassed = 0;
int gFailed = 0;

void check(bool condition, const char* expr, const char* file, int line) {
    if (condition) {
        ++gPassed;
    } else {
        ++gFailed;
        std::cerr << "[FAIL] " << file << ":" << line << " -> " << expr << "\n";
    }
}

#define NEXUS_ASSERT(cond) check((cond), #cond, __FILE__, __LINE__)

void pump(
    nexus::server::DedicatedServer& srv,
    nexus::client::GameClient& c1,
    nexus::client::GameClient* c2 = nullptr,
    int loops = 8) {
    for (int i = 0; i < loops; ++i) {
        srv.tick();
        c1.tick();
        if (c2) c2->tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }
}

void testCryptoAndBitStream() {
    using namespace nexus::core;
    // NIST FIPS 180-4 test vector for "abc"
    const std::string digest = Sha256::hashHex("abc");
    NEXUS_ASSERT(digest == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    BitStream bs;
    bs.writeU32(0x4E584D50U);
    bs.writeVec3({12.5f, -4.25f, 3.0f});
    NEXUS_ASSERT(bs.writeString("NexusMobile"));

    BitStream reader(bs.data());
    std::uint32_t magic = 0;
    Vec3 pos{};
    std::string label;
    NEXUS_ASSERT(reader.readU32(magic) && magic == 0x4E584D50U);
    NEXUS_ASSERT(reader.readVec3(pos) && std::abs(pos.x - 12.5f) < 1e-4f && std::abs(pos.y + 4.25f) < 1e-4f);
    NEXUS_ASSERT(reader.readString(label) && label == "NexusMobile");
    NEXUS_ASSERT(reader.remainingBytes() == 0);

    // Truncated packet must fail gracefully without overread
    std::uint8_t extra = 0;
    NEXUS_ASSERT(!reader.readU8(extra));
}

void testElementTreeAndEvents() {
    using namespace nexus::core;
    ElementTree tree;
    const EntityId zone = tree.createElement(EntityType::Zone, "garage", "Garage Sud", {10.0f, 10.0f, 0.0f});
    const EntityId car = tree.createElement(EntityType::Vehicle, "sedan", "Berline", {11.0f, 10.0f, 0.0f}, zone);
    const EntityId farCar = tree.createElement(EntityType::Vehicle, "truck", "Camion", {95.0f, 95.0f, 0.0f});

    const auto nearHits = tree.queryRadius({10.0f, 10.0f, 0.0f}, 5.0f);
    NEXUS_ASSERT(nearHits.size() == 2);

    // Destroying parent must cascade-destroy child vehicle
    NEXUS_ASSERT(tree.destroyElement(zone));
    NEXUS_ASSERT(tree.find(car) == nullptr);
    NEXUS_ASSERT(tree.find(farCar) != nullptr);

    EventBus bus;
    bus.registerEvent("onPublicPing", true);
    bus.registerEvent("onAdminGrant", false);

    int count = 0;
    bus.subscribe("onPublicPing", [&](EventPayload&) { ++count; }, "res:test");

    EventPayload remoteOk{"onPublicPing", 1, 2, true, false, {}};
    NEXUS_ASSERT(bus.emit(remoteOk) && count == 1);

    // Remote trigger of non-remote event must be blocked by security policy
    EventPayload remoteAttack{"onAdminGrant", 1, 2, true, false, {}};
    NEXUS_ASSERT(!bus.emit(remoteAttack));

    // Unsubscribing resource owner cleans up its hooks
    NEXUS_ASSERT(bus.unsubscribeOwner("res:test") == 1);
    NEXUS_ASSERT(bus.emit(remoteOk) && count == 1);
}

void testPermissionsRbac() {
    using namespace nexus::core;
    PermissionEngine perms;
    perms.defineRole({"civilian", {}, {"vehicle.enter", "vehicle.drive", "player.greet"}, {}});
    perms.defineRole({"police", {"civilian"}, {"police.*"}, {}});
    perms.defineRole({"suspended", {"civilian"}, {}, {"vehicle.drive"}});

    perms.assignEntityRole(101, "police");
    perms.assignEntityRole(102, "suspended");

    NEXUS_ASSERT(perms.hasPermission(101, "vehicle.drive"));
    NEXUS_ASSERT(perms.hasPermission(101, "police.cuff"));
    NEXUS_ASSERT(!perms.hasPermission(102, "police.cuff"));
    // Explicit deny overrides inherited civilian permission
    NEXUS_ASSERT(!perms.hasPermission(102, "vehicle.drive"));
    NEXUS_ASSERT(perms.hasPermission(102, "vehicle.enter"));
}

void testProfileValidationAndSecurity() {
    using namespace nexus::config;

    // 1. Both shipped production profiles must validate cleanly
    auto vice = ServerProfile::fromFile("profiles/vice_miami_rp.json");
    NEXUS_ASSERT(vice.ok);
    auto metro = ServerProfile::fromFile("profiles/metro_state_tactical.json");
    NEXUS_ASSERT(metro.ok);

    // 2. Path traversal in server_id must be rejected
    const std::string maliciousPathJson = R"({
        "schema_version": "1.0.0",
        "profile_version": "1.0.0",
        "identity": { "server_id": "../escape", "name": "Bad" }
    })";
    NEXUS_ASSERT(!ServerProfile::fromJsonString(maliciousPathJson).ok);

    // 3. Cyclic radial submenu graph must be detected and rejected!
    const std::string cyclicRadialJson = R"({
        "schema_version": "1.0.0",
        "profile_version": "1.0.0",
        "identity": { "server_id": "cycle_srv", "name": "Cycle Test" },
        "default_role": "civ",
        "roles": [{ "name": "civ", "allow": ["a.test"] }],
        "actions": [{ "id": "a.test", "label": "Test", "max_distance_m": 2.0 }],
        "radial_menus": [
            { "id": "m1", "title": "M1", "slices": [{ "id": "s1", "label": "To2", "submenu_id": "m2" }] },
            { "id": "m2", "title": "M2", "slices": [{ "id": "s2", "label": "To1", "submenu_id": "m1" }] }
        ]
    })";
    const auto cycleRes = ServerProfile::fromJsonString(cyclicRadialJson);
    NEXUS_ASSERT(!cycleRes.ok);
}

void testLuaSandboxAndResourceManager() {
    using namespace nexus;
    core::ElementTree world;
    core::PermissionEngine perms;
    core::EventBus bus;

    scripting::ScriptRuntime sandbox("untrusted_test", true, world, perms, bus, 5000);

    // 1. OS & IO libraries must not exist in sandbox
    auto ioCheck = sandbox.executeCode("assert(io == nil and os == nil and dofile == nil and package == nil)");
    NEXUS_ASSERT(ioCheck.ok);

    // 2. Infinite loop must be killed cleanly by CPU instruction quota hook
    auto loopCheck = sandbox.executeCode("while true do end");
    NEXUS_ASSERT(!loopCheck.ok);

    // 3. Resource topological loading & SHA-256 verification
    auto vice = config::ServerProfile::fromFile("profiles/vice_miami_rp.json");
    NEXUS_ASSERT(vice.ok);

    scripting::ResourceManager mgr(true, world, perms, bus);
    mgr.setRootDirectory("resources");
    auto startSt = mgr.startForProfile(vice.value, false);
    NEXUS_ASSERT(startSt.ok);
    NEXUS_ASSERT(mgr.getResourceState("core_vehicles") == scripting::ResourceState::Running);
    NEXUS_ASSERT(mgr.getResourceState("core_roleplay") == scripting::ResourceState::Running);

    // Hot-restart isolation test
    NEXUS_ASSERT(mgr.restartResource("core_vehicles").ok);
    NEXUS_ASSERT(mgr.getResourceState("core_vehicles") == scripting::ResourceState::Running);

    // Tampered SHA-256 hash in profile must block resource startup
    config::ServerProfile strictProfile = vice.value;
    strictProfile.allowedResources[0].sha256 =
        "0000000000000000000000000000000000000000000000000000000000000000";
    NEXUS_ASSERT(!mgr.startForProfile(strictProfile, true).ok);
}

void testRadialMenuTouchAndSubmenus() {
    using namespace nexus;
    auto vice = config::ServerProfile::fromFile("profiles/vice_miami_rp.json");
    NEXUS_ASSERT(vice.ok);

    core::ElementTree world;
    core::PermissionEngine perms;
    core::ContextualInteractionEngine interactions;
    core::EventBus clientBus;
    vice.value.applyToCore(perms, interactions);

    const auto player = world.createElement(core::EntityType::Player, "player", "Hero", {0.0f, 0.0f, 0.0f});
    perms.assignEntityRole(player, "civilian");
    const auto veh = world.createElement(core::EntityType::Vehicle, "car", "Banshee", {1.5f, 0.0f, 0.0f});
    world.setOwner(veh, player);
    world.setState(veh, "locked", "false");

    ui::RadialMenuEngine radial;
    radial.loadFromProfile(vice.value);

    // Open named multi-level hub menu ("quick_hub" has 3 slices: 0=[0..120] Véhicule submenu, 1=[120..240] Citoyen, 2=[240..360] Saluer)
    NEXUS_ASSERT(radial.openNamedMenu("quick_hub", player, veh, world, perms, interactions));
    NEXUS_ASSERT(radial.activeSlices().size() == 3);

    // Touch inside center deadzone -> -1
    NEXUS_ASSERT(radial.updateTouchVector(0.05f, -0.05f) == -1);

    // Swipe top-right (~45 deg -> slice 0 "Véhicule" submenu)
    NEXUS_ASSERT(radial.updateTouchVector(0.6f, -0.6f) == 0);
    auto subCommit = radial.commitSelection(world, perms, interactions, clientBus);
    // Opening a submenu keeps radial open and transitions active menu to "Actions Véhicule" (4 slices)
    NEXUS_ASSERT(!subCommit.ok && radial.isOpen());
    NEXUS_ASSERT(radial.activeSlices().size() == 4);

    // Select slice 2 ("Conduire" -> [180..270 deg], swipe bottom-left (-0.7, +0.2) -> ~254 deg -> index 2)
    int idx = radial.updateTouchVector(-0.7f, 0.2f);
    NEXUS_ASSERT(idx == 2);

    bool eventFired = false;
    clientBus.subscribe("onClientVehicleDrive", [&](core::EventPayload&) { eventFired = true; });
    auto leafCommit = radial.commitSelection(world, perms, interactions, clientBus);
    NEXUS_ASSERT(leafCommit.ok);
    NEXUS_ASSERT(leafCommit.value.actionId == "vehicle.drive");
    NEXUS_ASSERT(eventFired);
    NEXUS_ASSERT(!radial.isOpen());
}

void testEndToEndMultiplayerAndDynamicProfiles() {
    using namespace nexus;

    server::DedicatedServer serverVice;
    server::DedicatedServer serverMetro;
    NEXUS_ASSERT(serverVice.boot("profiles/vice_miami_rp.json", "resources", 0).ok);
    NEXUS_ASSERT(serverMetro.boot("profiles/metro_state_tactical.json", "resources", 0).ok);

    client::GameClient civilianClient;
    client::GameClient officerClient;
    civilianClient.setResourcesRoot("resources");
    officerClient.setResourcesRoot("resources");

    NEXUS_ASSERT(civilianClient.connectToServer("127.0.0.1", serverVice.boundPort(), "Alex_Civ", "civilian").ok);
    NEXUS_ASSERT(officerClient.connectToServer("127.0.0.1", serverVice.boundPort(), "Officer_Mia", "police").ok);
    pump(serverVice, civilianClient, &officerClient);

    NEXUS_ASSERT(civilianClient.isConnected() && officerClient.isConnected());
    NEXUS_ASSERT(civilianClient.uiState().theme().primaryColor == "#00E5FF");
    NEXUS_ASSERT(civilianClient.uiState().hud().minimap.enabled);

    // Spawn a locked vehicle owned by Officer_Mia at (1.5, 0, 0)
    const auto patrolCar = serverVice.spawnWorldEntity(
        core::EntityType::Vehicle, "cruiser", "Patrol Interceptor", {1.5f, 0.0f, 0.0f}, officerClient.localPlayerId());
    serverVice.world().setState(patrolCar, "locked", "true");

    // 1. Civilian tries to unlock Officer's vehicle -> MUST BE REJECTED by authoritative server!
    civilianClient.sendActionRequest("vehicle.toggle_lock", patrolCar);
    pump(serverVice, civilianClient, &officerClient);
    auto civLockRes = civilianClient.popLastActionResult();
    NEXUS_ASSERT(civLockRes.has_value() && !civLockRes->success);
    NEXUS_ASSERT(serverVice.world().find(patrolCar)->getState("locked") == "true");

    // 2. Officer unlocks own vehicle -> SUCCEEDS via Lua 5.4 core_vehicles:toggleLock!
    officerClient.sendActionRequest("vehicle.toggle_lock", patrolCar);
    pump(serverVice, civilianClient, &officerClient);
    auto offLockRes = officerClient.popLastActionResult();
    NEXUS_ASSERT(offLockRes.has_value() && offLockRes->success);
    NEXUS_ASSERT(serverVice.world().find(patrolCar)->getState("locked") == "false");

    // 3. Now that vehicle is unlocked, ContextualInteractionEngine offers "Conduire" without typing commands!
    const auto ctx = civilianClient.scanNearbyInteractions();
    bool driveOffered = false;
    for (const auto& cand : ctx) {
        if (cand.targetId == patrolCar) {
            for (const auto& a : cand.availableActions) {
                if (a.actionId == "vehicle.drive") driveOffered = true;
            }
        }
    }
    NEXUS_ASSERT(driveOffered);

    // 4. Anti-Speedhack / Anti-Teleport check: civilian attempts 500m instant teleport in 50ms -> clamped by server!
    civilianClient.sendLocalMovement({500.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, 0.05f);
    pump(serverVice, civilianClient, &officerClient);
    const auto* authCiv = serverVice.world().find(civilianClient.localPlayerId());
    NEXUS_ASSERT(authCiv != nullptr && authCiv->position.x < 5.0f);

    // 5. Officer cuffs civilian -> trading with cuffed civilian becomes forbidden
    officerClient.sendActionRequest("police.cuff_player", civilianClient.localPlayerId());
    pump(serverVice, civilianClient, &officerClient);
    auto cuffRes = officerClient.popLastActionResult();
    NEXUS_ASSERT(cuffRes.has_value() && cuffRes->success);
    NEXUS_ASSERT(serverVice.world().find(civilianClient.localPlayerId())->getState("cuffed") == "true");

    officerClient.sendActionRequest("player.trade", civilianClient.localPlayerId());
    pump(serverVice, civilianClient, &officerClient);
    auto tradeRes = officerClient.popLastActionResult();
    NEXUS_ASSERT(tradeRes.has_value() && !tradeRes->success);

    // 6. Hot-swap client from Vice Miami RP to Metro State Tactical Hardcore RP!
    civilianClient.disconnect();
    NEXUS_ASSERT(civilianClient.connectToServer("127.0.0.1", serverMetro.boundPort(), "Alex_Civ", "resident").ok);
    pump(serverMetro, civilianClient);

    NEXUS_ASSERT(civilianClient.isConnected());
    NEXUS_ASSERT(civilianClient.activeProfile().identity.serverId == "metro_state_tactical");
    NEXUS_ASSERT(civilianClient.uiState().theme().primaryColor == "#F59E0B");
    NEXUS_ASSERT(!civilianClient.uiState().hud().minimap.enabled);
    NEXUS_ASSERT(!civilianClient.uiState().features().playerTrading);
    NEXUS_ASSERT(std::abs(civilianClient.activeProfile().gameplay.interactionRadiusMeters - 3.0f) < 1e-4f);

    civilianClient.disconnect();
    officerClient.disconnect();
    serverVice.shutdown();
    serverMetro.shutdown();
}

} // namespace

int main() {
    nexus::core::Logger::setMinLevel(nexus::core::LogLevel::Warn);

    std::cout << "[TEST] 1/7 Crypto SHA-256 & Safe BitStream...\n";
    testCryptoAndBitStream();

    std::cout << "[TEST] 2/7 ElementTree & EventBus Security...\n";
    testElementTreeAndEvents();

    std::cout << "[TEST] 3/7 PermissionEngine RBAC...\n";
    testPermissionsRbac();

    std::cout << "[TEST] 4/7 ServerProfile Validator & Cycle Detection...\n";
    testProfileValidationAndSecurity();

    std::cout << "[TEST] 5/7 Lua 5.4 Sandbox, CPU Quota & ResourceManager...\n";
    testLuaSandboxAndResourceManager();

    std::cout << "[TEST] 6/7 RadialMenuEngine Polar Touch & Submenus...\n";
    testRadialMenuTouchAndSubmenus();

    std::cout << "[TEST] 7/7 End-to-End UDP Multiplayer, Anti-Cheat & Dynamic Profile Swap...\n";
    testEndToEndMultiplayerAndDynamicProfiles();

    std::cout << "\n======================================================\n";
    std::cout << " RESULTS: " << gPassed << " assertions passed, " << gFailed << " failed.\n";
    std::cout << "======================================================\n";
    return (gFailed == 0) ? 0 : 1;
}
