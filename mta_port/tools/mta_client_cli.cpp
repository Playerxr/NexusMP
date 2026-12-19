/*****************************************************************************
 *  mta_client_cli — Outil de test d'intégration E2E contre le véritable serveur
 *  officiel upstream/mtasa-blue (mta-server64 + core.so + xmll.so + deathmatch.so
 *  + notre module open-source GPLv3 net.so).
 *  Exécute le même code MtaClientSession / OpenMtaClientNet compilé dans
 *  libmta_android_core.so sur Android.
 *****************************************************************************/
#include "mta_port/mta_client_session.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

int main(int argc, char** argv) {
    std::string host = "127.0.0.1";
    unsigned short port = 22003;
    std::string nick = "AndroidPortBot";
    std::vector<std::string> cmdsToSend;
    std::vector<std::string> expectChats;
    std::string expectResource;
    int expectEntityModel = -1;
    std::string expectEventName;
    bool hasPureSyncTarget = false;
    float syncX = 0.0f, syncY = 0.0f, syncZ = 0.0f;
    std::string sendEventName;
    std::vector<std::string> sendEventArgs;
    int timeoutMs = 15000;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--host" && i + 1 < argc) host = argv[++i];
        else if (arg == "--port" && i + 1 < argc) port = static_cast<unsigned short>(std::atoi(argv[++i]));
        else if (arg == "--nick" && i + 1 < argc) nick = argv[++i];
        else if (arg == "--cmd" && i + 1 < argc) cmdsToSend.push_back(argv[++i]);
        else if (arg == "--expect-chat" && i + 1 < argc) expectChats.push_back(argv[++i]);
        else if (arg == "--expect-resource" && i + 1 < argc) expectResource = argv[++i];
        else if (arg == "--expect-entity-model" && i + 1 < argc) expectEntityModel = std::atoi(argv[++i]);
        else if (arg == "--expect-event" && i + 1 < argc) expectEventName = argv[++i];
        else if (arg == "--send-puresync" && i + 1 < argc) {
            if (std::sscanf(argv[++i], "%f,%f,%f", &syncX, &syncY, &syncZ) == 3) {
                hasPureSyncTarget = true;
            }
        }
        else if (arg == "--send-event" && i + 1 < argc) sendEventName = argv[++i];
        else if (arg == "--send-event-arg" && i + 1 < argc) sendEventArgs.push_back(argv[++i]);
        else if (arg == "--timeout-ms" && i + 1 < argc) timeoutMs = std::atoi(argv[++i]);
    }

    std::cout << "[mta_client_cli] Connexion protocole MTA réel vers "
              << host << ":" << port << " (nick=" << nick << ")...\n";

    mta_port::client_logic::MtaClientSession session;
    if (!session.connect(host, port, nick)) {
        std::cerr << "[FAIL] Echec d'ouverture UDP : " << session.disconnectReason() << "\n";
        return 1;
    }

    const auto start = std::chrono::steady_clock::now();
    bool joinedLogged = false;
    std::chrono::steady_clock::time_point joinedAt{};
    bool spawnReceived = false;
    bool pureSyncSent = !hasPureSyncTarget;
    std::chrono::steady_clock::time_point pureSyncSentAt{};
    bool eventSent = sendEventName.empty();
    bool cmdsSent = cmdsToSend.empty();
    bool resMatched = expectResource.empty();
    bool entityMatched = (expectEntityModel < 0);
    ElementID matchedEntityId = INVALID_ELEMENT_ID;
    bool eventMatched = expectEventName.empty();
    std::vector<bool> chatMatchedFlags(expectChats.size(), false);

    while (true) {
        session.pulse();

        const auto st = session.status();
        if (st == mta_port::client_logic::MtaSessionStatus::DISCONNECTED) {
            std::cerr << "[FAIL] Session interrompue : " << session.disconnectReason() << "\n";
            return 2;
        }

        if (st == mta_port::client_logic::MtaSessionStatus::JOINED && !joinedLogged) {
            std::cout << "[PASS] Handshake MTA réel complet ! server='" << session.serverName()
                      << "' version='" << session.serverVersionText()
                      << "' localPlayerID=" << session.localPlayerId().Value()
                      << " rootID=" << session.rootElementId().Value() << "\n";
            joinedLogged = true;
            joinedAt = std::chrono::steady_clock::now();
        }

        const auto spawn = session.consumePendingSpawnPoint();
        if (spawn.valid && !spawnReceived) {
            std::cout << "[PASS] PACKET_ID_PLAYER_SPAWN reçu : pos=("
                      << spawn.x << ", " << spawn.y << ", " << spawn.z
                      << ") skin=" << spawn.skinModel
                      << " timeCtx=" << static_cast<int>(session.localSyncTimeContext()) << "\n";
            spawnReceived = true;
        }

        if (!resMatched && session.resourceManager().findByName(expectResource) != nullptr) {
            std::cout << "[PASS] Ressource serveur reçue via PACKET_ID_RESOURCE_START: "
                      << expectResource << "\n";
            resMatched = true;
        }

        if (!entityMatched) {
            for (const auto& e : session.syncedWorldEntities()) {
                if (!e.isLocalPlayer && static_cast<int>(e.modelId) == expectEntityModel) {
                    matchedEntityId = e.elementId;
                    std::cout << "[PASS] Entité serveur reçue via PACKET_ID_ENTITY_ADD: id="
                              << e.elementId << " type=" << ClientEntityTypeToString(e.type)
                              << " model=" << e.modelId << " pos=("
                              << e.x << ", " << e.y << ", " << e.z << ")\n";
                    entityMatched = true;
                    break;
                }
            }
        }

        if (!eventMatched) {
            for (const auto& ev : session.recentLuaEvents()) {
                if (ev.eventName == expectEventName) {
                    std::cout << "[PASS] PACKET_ID_LUA_EVENT serveur->client reçu : "
                              << ev.eventName << " (args=" << ev.args.size() << ")\n";
                    eventMatched = true;
                    break;
                }
            }
        }

        const auto now = std::chrono::steady_clock::now();
        const auto sinceJoinMs = joinedLogged
            ? std::chrono::duration_cast<std::chrono::milliseconds>(now - joinedAt).count()
            : 0;

        // Étape A : envoie PACKET_ID_PLAYER_PURESYNC après réception du spawn (ou 300ms post-join)
        if (joinedLogged && !pureSyncSent && (spawnReceived || sinceJoinMs >= 300)) {
            std::cout << "[mta_client_cli] Envoi PACKET_ID_PLAYER_PURESYNC pos=("
                      << syncX << ", " << syncY << ", " << syncZ
                      << ") timeCtx=" << static_cast<int>(session.localSyncTimeContext()) << "\n";
            session.sendPlayerPureSync(syncX, syncY, syncZ, 0.5f);
            pureSyncSent = true;
            pureSyncSentAt = now;
        }

        // Étape B : envoie PACKET_ID_LUA_EVENT client->serveur (triggerServerEvent)
        if (joinedLogged && !eventSent && (entityMatched || sinceJoinMs >= 350)) {
            const ElementID srcId = (matchedEntityId != INVALID_ELEMENT_ID)
                ? matchedEntityId
                : session.localPlayerId();
            std::cout << "[mta_client_cli] Envoi PACKET_ID_LUA_EVENT '" << sendEventName
                      << "' sourceId=" << srcId.Value() << " args=" << sendEventArgs.size() << "\n";
            session.sendServerEvent(sendEventName, srcId, sendEventArgs);
            eventSent = true;
        }

        // Étape C : envoie les commandes (après pureSync + 150ms pour laisser le serveur traiter la position)
        if (joinedLogged && !cmdsSent && pureSyncSent) {
            const auto sinceSyncMs = hasPureSyncTarget
                ? std::chrono::duration_cast<std::chrono::milliseconds>(now - pureSyncSentAt).count()
                : sinceJoinMs;
            if ((hasPureSyncTarget && sinceSyncMs >= 150) || (!hasPureSyncTarget && (resMatched || sinceJoinMs >= 250))) {
                for (const auto& cmd : cmdsToSend) {
                    std::cout << "[mta_client_cli] Envoi PACKET_ID_COMMAND: '" << cmd << "'\n";
                    session.sendCommand(cmd);
                }
                cmdsSent = true;
            }
        }

        // Vérifie tous les motifs chat attendus
        bool allChatsMatched = true;
        const auto chatLines = session.chatLog();
        for (std::size_t idx = 0; idx < expectChats.size(); ++idx) {
            if (!chatMatchedFlags[idx]) {
                for (const auto& line : chatLines) {
                    if (line.text.find(expectChats[idx]) != std::string::npos) {
                        std::cout << "[PASS] PACKET_ID_CHAT_ECHO attendu reçu : " << line.text << "\n";
                        chatMatchedFlags[idx] = true;
                        break;
                    }
                }
            }
            if (!chatMatchedFlags[idx]) allChatsMatched = false;
        }

        if (pureSyncSent && eventSent && cmdsSent && resMatched && entityMatched && eventMatched && allChatsMatched) {
            break;
        }

        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - start).count();
        if (elapsed >= timeoutMs) {
            std::cerr << "[FAIL] Timeout après " << timeoutMs << " ms.\n"
                      << "  resMatched=" << resMatched
                      << " entityMatched=" << entityMatched
                      << " eventMatched=" << eventMatched
                      << " pureSyncSent=" << pureSyncSent
                      << " eventSent=" << eventSent
                      << " cmdsSent=" << cmdsSent
                      << " allChatsMatched=" << allChatsMatched << "\n"
                      << "  Snapshot: " << session.buildSessionSnapshotJson() << "\n";
            session.disconnect();
            return 3;
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    std::cout << "[INFO] Snapshot final: " << session.buildSessionSnapshotJson() << "\n";
    session.disconnect();
    return 0;
}
