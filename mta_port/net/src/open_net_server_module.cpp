/*****************************************************************************
 *  mta_port — Module partagé drop-in net.so open-source GPLv3 pour mta-server64
 *  Exporte l'ABI exact attendu par upstream/mtasa-blue/Server/core/CServerImpl.cpp
 *  et Server/mods/deathmatch/logic/net/CNetBuffer.cpp :
 *    - CheckCompatibility(unsigned long, unsigned long*)
 *    - InitNetServerInterface()
 *    - ReleaseNetServerInterface()
 *    - NetServer_NotifyHqReachable(int)
 *****************************************************************************/
#include "mta_port/open_server_net.hpp"

#include <version.h>

#include <memory>
#include <mutex>

namespace {

std::mutex gModuleMutex;
std::unique_ptr<mta_port::net::OpenMtaServerNet> gNetServerInstance;

}  // namespace

MTAEXPORT unsigned long CheckCompatibility(unsigned long ulNetModuleVersion, unsigned long* pulOutVersion) {
    if (ulNetModuleVersion == 1 && pulOutVersion) {
        *pulOutVersion = static_cast<unsigned long>(MTA_DM_SERVER_NET_MODULE_VERSION);
        return 0;
    }
    if (ulNetModuleVersion == static_cast<unsigned long>(MTA_DM_SERVER_NET_MODULE_VERSION)) {
        return 1;
    }
    return 0;
}

MTAEXPORT CNetServer* InitNetServerInterface() {
    std::lock_guard<std::mutex> lock(gModuleMutex);
    if (!gNetServerInstance) {
        gNetServerInstance = std::make_unique<mta_port::net::OpenMtaServerNet>();
    }
    return gNetServerInstance.get();
}

MTAEXPORT void ReleaseNetServerInterface() {
    std::lock_guard<std::mutex> lock(gModuleMutex);
    if (gNetServerInstance) {
        gNetServerInstance->StopNetwork();
        gNetServerInstance.reset();
    }
}

MTAEXPORT void NetServer_NotifyHqReachable(int /*reachable*/) {
    // Hook optionnel appelé par CNetBuffer.cpp
}
