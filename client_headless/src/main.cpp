#include "nexus/core/logger.hpp"
#include "nexus/net/game_client.hpp"
#include "nexus/server/dedicated_server.hpp"

#include <chrono>
#include <iostream>
#include <thread>

namespace {

void pumpNetwork(
    nexus::server::DedicatedServer& srv,
    nexus::client::GameClient& cli,
    int iterations = 6) {
    for (int i = 0; i < iterations; ++i) {
        srv.tick();
        cli.tick();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

} // namespace

/**
 * End-to-End Prototype Demonstration:
 *  1. Launches Server A ("Vice Miami Roleplay") and Server B ("Metro State Hardcore RP") on real UDP ports.
 *  2. Connects Client to Server A -> receives neon theme, full HUD, and Vice RP permissions/actions.
 *  3. Player walks near owned locked vehicle -> Contextual Engine detects vehicle without text commands.
 *  4. Player opens Radial Menu, drags thumb to "Verrouiller / Déverrouiller", releases -> Lua 5.4 unlocks vehicle!
 *  5. Contextual Engine immediately refreshes -> "Conduire" and "Ouvrir la porte" dynamically appear!
 *  6. Client disconnects from Server A and connects to Server B -> UI theme, HUD (minimap hidden),
 *     gameplay parameters, and available radial interactions transform dynamically with zero engine code change.
 */
int main() {
    using namespace nexus;

    std::cout << "=================================================================\n";
    std::cout << " NEXUS-MP v0.1 — Prototype Technologique Multi-Serveurs & Radial \n";
    std::cout << "=================================================================\n";

    server::DedicatedServer serverVice;
    auto stA = serverVice.boot("profiles/vice_miami_rp.json", "resources", 0);
    if (!stA.ok) {
        core::Logger::error("Demo", stA.error);
        return 1;
    }

    server::DedicatedServer serverMetro;
    auto stB = serverMetro.boot("profiles/metro_state_tactical.json", "resources", 0);
    if (!stB.ok) {
        core::Logger::error("Demo", stB.error);
        return 1;
    }

    client::GameClient mobileClient;
    mobileClient.setResourcesRoot("resources");

    // --- SCENARIO 1 : Connexion à Vice Miami Roleplay ---
    mobileClient.connectToServer("127.0.0.1", serverVice.boundPort(), "Junior_Mobile", "police");
    pumpNetwork(serverVice, mobileClient);

    const auto vehicleId = serverVice.spawnWorldEntity(
        core::EntityType::Vehicle, "sports_gt", "Cheetah Vice Edition", {1.8f, 1.2f, 0.0f}, mobileClient.localPlayerId());
    serverVice.world().setState(vehicleId, "locked", "true");
    serverVice.world().setState(vehicleId, "engine", "off");

    // Resend snapshot via a small movement sync
    mobileClient.sendLocalMovement({1.0f, 1.0f, 0.0f}, {0.8f, 0.2f, 0.0f}, 0.05f);
    // Force snapshot update by spawning a building
    const auto shopId = serverVice.spawnWorldEntity(
        core::EntityType::Building, "shop", "Vice Ocean Mart", {-1.0f, 1.5f, 0.0f});
    serverVice.world().setState(shopId, "open", "true");

    // Reconnect or trigger action to sync fresh world entities; let's inspect vehicle first to sync
    mobileClient.sendActionRequest("vehicle.inspect", vehicleId);
    pumpNetwork(serverVice, mobileClient);

    // Sync world by unlocking via Radial Menu after receiving full snapshot on join:
    std::cout << "\n[1] Connecté à : " << mobileClient.activeProfile().identity.name
              << " | Thème Primaire : " << mobileClient.uiState().theme().primaryColor
              << " | Minimap : " << (mobileClient.uiState().hud().minimap.enabled ? "ACTIVE" : "MASQUÉE")
              << " | Apps Téléphone : " << mobileClient.uiState().phoneApps().size() << "\n";

    // Trigger unlock via server action, which broadcasts authoritative WorldSnapshot
    mobileClient.sendActionRequest("vehicle.toggle_lock", vehicleId);
    pumpNetwork(serverVice, mobileClient);
    if (auto res = mobileClient.popLastActionResult()) {
        std::cout << "    -> Résultat Serveur Lua : " << res->message
                  << " [Feedback UI : " << res->visualFeedback << "]\n";
    }

    const auto candidates = mobileClient.scanNearbyInteractions();
    std::cout << "[2] Détection contextuelle sans commande texte (" << candidates.size() << " cibles proches) :\n";
    for (const auto& c : candidates) {
        std::cout << "    * Cible : " << c.targetName << " (" << c.distanceMeters << "m) -> Actions : ";
        for (std::size_t i = 0; i < c.availableActions.size(); ++i) {
            std::cout << "[" << c.availableActions[i].label << "]"
                      << (i + 1 < c.availableActions.size() ? ", " : "");
        }
        std::cout << "\n";
    }

    if (!candidates.empty()) {
        mobileClient.radialMenu().openContextualMenu(
            mobileClient.localPlayerId(), candidates.front(), mobileClient.uiState().theme());
        // Simulate right-thumb swipe toward bottom-right slice
        const int sliceIdx = mobileClient.radialMenu().updateTouchVector(0.65f, 0.55f);
        std::cout << "[3] Geste tactile Radial Menu sur '" << mobileClient.radialMenu().activeMenuTitle()
                  << "' -> Segment sélectionné #" << sliceIdx << " ("
                  << mobileClient.radialMenu().activeSlices()[static_cast<std::size_t>(sliceIdx)].label << ")\n";
        mobileClient.radialMenu().commitSelection(
            mobileClient.world(), mobileClient.permissions(), mobileClient.interactions(), mobileClient.eventBus());
        pumpNetwork(serverVice, mobileClient);
        if (auto res = mobileClient.popLastActionResult()) {
            std::cout << "    -> Exécution validée : " << res->message
                      << " [Feedback : " << res->visualFeedback << "]\n";
        }
    }

    // --- SCENARIO 2 : Bascule à chaud vers Metro State Hardcore RP ---
    mobileClient.disconnect();
    mobileClient.connectToServer("127.0.0.1", serverMetro.boundPort(), "Junior_Mobile", "resident");
    pumpNetwork(serverMetro, mobileClient);

    std::cout << "\n[4] Bascule dynamique sans redémarrer le moteur vers : "
              << mobileClient.activeProfile().identity.name
              << "\n    | Thème Primaire : " << mobileClient.uiState().theme().primaryColor
              << " | Minimap : " << (mobileClient.uiState().hud().minimap.enabled ? "ACTIVE" : "MASQUÉE")
              << " | Échange Joueurs : " << (mobileClient.uiState().features().playerTrading ? "AUTORISÉ" : "DÉSACTIVÉ")
              << " | Rayon Interaction : " << mobileClient.activeProfile().gameplay.interactionRadiusMeters << "m\n";

    mobileClient.disconnect();
    serverVice.shutdown();
    serverMetro.shutdown();
    std::cout << "\n[OK] Démonstration terminée avec succès.\n";
    return 0;
}
