/*****************************************************************************
 *  mta_client_cli — Outil de test d'intégration E2E contre le véritable serveur
 *  officiel upstream/mtasa-blue (mta-server64 + core.so + xmll.so + deathmatch.so
 *  + notre module open-source GPLv3 net.so).
 *  Exécute le même code MtaClientSession / OpenMtaClientNet compilé dans
 *  libmta_android_core.so sur Android.
 *****************************************************************************/
#include "mta_port/mta_client_session.hpp"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

int main(int argc, char** argv) {
    std::string host = "127.0.0.1";
    unsigned short port = 22003;
    std::string nick = "AndroidPortBot";
    std::string cmdToSend;
    std::string expectChatSubstring;
    std::string expectResource;
    int timeoutMs = 15000;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--host" && i + 1 < argc) host = argv[++i];
        else if (arg == "--port" && i + 1 < argc) port = static_cast<unsigned short>(std::atoi(argv[++i]));
        else if (arg == "--nick" && i + 1 < argc) nick = argv[++i];
        else if (arg == "--cmd" && i + 1 < argc) cmdToSend = argv[++i];
        else if (arg == "--expect-chat" && i + 1 < argc) expectChatSubstring = argv[++i];
        else if (arg == "--expect-resource" && i + 1 < argc) expectResource = argv[++i];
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
    bool cmdSent = false;
    bool chatMatched = expectChatSubstring.empty();
    bool resMatched = expectResource.empty();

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

        if (!resMatched && session.resourceManager().findByName(expectResource) != nullptr) {
            std::cout << "[PASS] Ressource serveur reçue via PACKET_ID_RESOURCE_START: "
                      << expectResource << "\n";
            resMatched = true;
        }

        // Attendre que InitialDataStream (ressources serveur ou 250ms) soit traité par deathmatch.so
        // afin que pPlayer->IsJoined() soit garanti vrai avant PACKET_ID_COMMAND.
        if (joinedLogged && !cmdSent) {
            const auto sinceJoinMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - joinedAt).count();
            if (resMatched || sinceJoinMs >= 250) {
                if (!cmdToSend.empty()) {
                    std::cout << "[mta_client_cli] Envoi PACKET_ID_COMMAND: '" << cmdToSend << "'\n";
                    session.sendCommand(cmdToSend);
                }
                cmdSent = true;
            }
        }

        if (!chatMatched) {
            for (const auto& line : session.chatLog()) {
                if (line.text.find(expectChatSubstring) != std::string::npos) {
                    std::cout << "[PASS] PACKET_ID_CHAT_ECHO attendu reçu : " << line.text << "\n";
                    chatMatched = true;
                    break;
                }
            }
        }

        if (cmdSent && chatMatched && resMatched) {
            break;
        }

        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start).count();
        if (elapsed >= timeoutMs) {
            std::cerr << "[FAIL] Timeout après " << timeoutMs << " ms.\n"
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
