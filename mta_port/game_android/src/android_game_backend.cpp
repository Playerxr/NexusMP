/*****************************************************************************
 *  mta_port — Implémentation de la couche d'adaptation Android pour CGame
 *  Exécute les diagnostics sur les véritables modules upstream/mtasa-blue :
 *    - Shared/XML (CXML + TinyXML-2)
 *    - vendor/lua (Lua 5.1.5 VM)
 *    - Shared/mods/deathmatch/logic/CZoneNames (R-Tree San Andreas)
 *    - Shared/sdk/net/SyncStructures.h via OpenNetBitStream
 *    - Client/sdk/game/CGame.h
 *****************************************************************************/
#define MTA_CLIENT 1

#include "mta_port/android_game_backend.hpp"
#include "mta_port/open_bitstream.hpp"
#include "mta_port/rw_path_util.hpp"

#include <CMatrix.h>
#include <CVector.h>
#include <CZoneNames.h>
#include <net/SyncStructures.h>
#include <version.h>
#include <xml/CXML.h>
#include <xml/CXMLFile.h>
#include <xml/CXMLNode.h>

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

#include <cmath>
#include <filesystem>
#include <mutex>
#include <sstream>

// Export officiel de upstream/mtasa-blue/Shared/XML/XML.cpp
extern "C" CXML* InitXMLInterface(const char* szSaveFlagDirectory);

// Fonctions clés Itanium ABI non-pures de upstream/mtasa-blue/Client/sdk/game/CGame.h (lignes 193-194)
// nécessaires pour émettre la vtable et le typeinfo de CGame sur GCC/Clang/Android NDK.
void CGame::SetJetpackWeaponEnabled(eWeaponType, bool) {}
bool CGame::GetJetpackWeaponEnabled(eWeaponType) { return false; }

namespace mta_port::game_android {

CXML* GetProcessXmlInterface() {
    static std::mutex xmlInitMutex;
    static CXML* xmlInstance = nullptr;
    std::lock_guard<std::mutex> lock(xmlInitMutex);
    if (!xmlInstance) {
        xmlInstance = InitXMLInterface(nullptr);
    }
    return xmlInstance;
}

namespace {

std::string escapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out += c; break;
        }
    }
    return out;
}

std::string detectArchString() {
#if defined(__aarch64__)
    #if defined(__ANDROID__)
        return "android-arm64-v8a";
    #else
        return "linux-arm64";
    #endif
#elif defined(__x86_64__)
    #if defined(__ANDROID__)
        return "android-x86_64";
    #else
        return "linux-x86_64";
    #endif
#elif defined(__arm__)
    return "android-armeabi-v7a";
#else
    return "unknown";
#endif
}

}  // namespace

MtaAndroidGameBackend::MtaAndroidGameBackend() = default;
MtaAndroidGameBackend::~MtaAndroidGameBackend() = default;

DWORD MtaAndroidGameBackend::GetSystemTime() {
    return static_cast<DWORD>(SharedUtil::GetTickCount32());
}

void MtaAndroidGameBackend::Reset() {
    m_gravity = 0.008f;
    m_gameSpeed = 1.0f;
    m_timeScale = 1.0f;
    m_minuteDuration = 1000;
    m_blurLevel = 0;
    m_cheats.clear();
}

void MtaAndroidGameBackend::SetJetpackWeaponEnabled(eWeaponType weaponType, bool bEnabled) {
    m_jetpackWeapons[static_cast<int>(weaponType)] = bEnabled;
}

bool MtaAndroidGameBackend::GetJetpackWeaponEnabled(eWeaponType weaponType) {
    const auto it = m_jetpackWeapons.find(static_cast<int>(weaponType));
    return it != m_jetpackWeapons.end() ? it->second : false;
}

bool MtaAndroidGameBackend::IsCheatEnabled(const char* szCheatName) {
    if (!szCheatName) return false;
    const auto it = m_cheats.find(szCheatName);
    return it != m_cheats.end() && it->second;
}

bool MtaAndroidGameBackend::SetCheatEnabled(const char* szCheatName, bool bEnable) {
    if (!szCheatName) return false;
    m_cheats[szCheatName] = bEnable;
    return true;
}

UserGameDataScan MtaAndroidGameBackend::scanUserGameDataDir(const std::string& userDir) const {
    UserGameDataScan scan{};
    scan.scannedPath = userDir;
    if (userDir.empty()) {
        return scan;
    }

    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path base(userDir);
    if (!fs::exists(base, ec) || !fs::is_directory(base, ec)) {
        return scan;
    }
    scan.directoryExists = true;

    const fs::path resolved = mta_port::rw::detectGtaDataRoot(base);
    const fs::path root = resolved.empty() ? base : resolved;
    scan.scannedPath = root.string();

    scan.hasGtaDat = !mta_port::rw::resolveCaseInsensitivePath(root, "data/gta.dat").empty();
    scan.hasHandlingCfg = !mta_port::rw::resolveCaseInsensitivePath(root, "data/handling.cfg").empty();
    scan.hasVehiclesIde = !mta_port::rw::resolveCaseInsensitivePath(root, "data/vehicles.ide").empty();
    scan.hasGta3Img =
        !mta_port::rw::resolveCaseInsensitivePath(root, "texdb/gta3.img").empty() ||
        !mta_port::rw::resolveCaseInsensitivePath(root, "models/gta3.img").empty();
    scan.readyForRenderWareLoader =
        scan.hasGtaDat && scan.hasHandlingCfg && scan.hasVehiclesIde && scan.hasGta3Img;
    return scan;
}

MtaPortDiagnostics MtaAndroidGameBackend::runSelfDiagnostics(const std::string& userGameDataDir) const {
    MtaPortDiagnostics diag{};
    diag.mtaVersion = MTA_DM_BUILDTAG_LONG;
    diag.targetArch = detectArchString();
    diag.bitstreamVersion = static_cast<unsigned short>(MTA_DM_BITSTREAM_VERSION);
    diag.cgameInterfaceBound = true;
    diag.renderWareBackendImplemented = false;
    diag.totalCGameSubsystems = 44;
    diag.implementedCGameSubsystems = 0;

    // 1. Test réel upstream/mtasa-blue/Shared/mods/deathmatch/logic/CZoneNames.cpp (Ganton / Los Santos)
    {
        CZoneNames zones;
        const CVector groveSt(2495.0f, -1686.0f, 13.5f);
        const char* z = zones.GetZoneName(groveSt);
        const char* c = zones.GetCityName(groveSt);
        diag.sampleZoneName = z ? z : "";
        diag.sampleCityName = c ? c : "";
        diag.zoneNamesOk = (diag.sampleZoneName == "Ganton" && diag.sampleCityName == "Los Santos");
    }

    // 2. Test réel upstream/mtasa-blue/Shared/XML/ (CXML + TinyXML-2)
    {
        CXML* xml = GetProcessXmlInterface();
        if (xml) {
            auto parsed = xml->ParseString(
                "<meta><info author=\"MTA-Android\" name=\"diag\"/><script src=\"client.lua\" type=\"client\"/></meta>");
            if (parsed && parsed->node && parsed->node->GetTagName() == "meta") {
                CXMLNode* scriptNode = parsed->node->FindSubNode("script", 0);
                diag.xmlEngineOk = (scriptNode != nullptr);
            }
        }
    }

    // 3. Test réel upstream/mtasa-blue/vendor/lua (Lua 5.1.5 VM — signature MTA luaL_newstate(void* mtasaowner))
    {
        lua_State* L = luaL_newstate(nullptr);
        if (L) {
            luaL_openlibs(L);
            const int status = luaL_dostring(L, "local t = {10, 20, 12}; local a,b,c = unpack(t); return a + b + c");
            if (status == 0 && lua_isnumber(L, -1)) {
                diag.lua51VmOk = (static_cast<int>(lua_tonumber(L, -1)) == 42);
            }
            lua_close(L);
        }
    }

    // 4. Test réel upstream/mtasa-blue/Shared/sdk/net/SyncStructures.h via OpenNetBitStream
    {
        mta_port::net::OpenNetBitStream bs;
        SPositionSync posOut(false);
        posOut.data.vecPosition = CVector(2495.25f, -1686.5f, 13.5f);
        SPlayerHealthSync hpOut;
        hpOut.data.fValue = 100.0f;
        SVehicleHealthSync vehHpOut;
        vehHpOut.data.fValue = 1000.0f;
        const ElementID elemOut(1337u);

        bs.Write(&posOut);
        bs.Write(&hpOut);
        bs.Write(&vehHpOut);
        bs.Write(elemOut);

        bs.ResetReadPointer();

        SPositionSync posIn(false);
        SPlayerHealthSync hpIn;
        SVehicleHealthSync vehHpIn;
        ElementID elemIn;

        const bool okRead =
            bs.Read(&posIn) && bs.Read(&hpIn) && bs.Read(&vehHpIn) && bs.Read(elemIn);
        const bool okValues =
            std::fabs(posIn.data.vecPosition.fX - 2495.25f) < 0.01f &&
            std::fabs(posIn.data.vecPosition.fY - (-1686.5f)) < 0.01f &&
            std::fabs(posIn.data.vecPosition.fZ - 13.5f) < 0.001f &&
            std::fabs(hpIn.data.fValue - 100.0f) < 1.1f &&
            std::fabs(vehHpIn.data.fValue - 1000.0f) < 1.0f &&
            elemIn.Value() == 1337u;
        diag.syncStructuresBitStreamOk = okRead && okValues;
    }

    diag.userDataScan = scanUserGameDataDir(userGameDataDir);
    return diag;
}

std::string MtaAndroidGameBackend::buildDiagnosticsJson(const std::string& userGameDataDir) const {
    const auto d = runSelfDiagnostics(userGameDataDir);
    std::ostringstream os;
    os << "{"
       << "\"mta_version\":\"" << escapeJson(d.mtaVersion) << "\","
       << "\"target_arch\":\"" << escapeJson(d.targetArch) << "\","
       << "\"bitstream_version\":" << d.bitstreamVersion << ","
       << "\"xml_engine_ok\":" << (d.xmlEngineOk ? "true" : "false") << ","
       << "\"lua51_vm_ok\":" << (d.lua51VmOk ? "true" : "false") << ","
       << "\"zone_names_ok\":" << (d.zoneNamesOk ? "true" : "false") << ","
       << "\"sample_zone\":\"" << escapeJson(d.sampleZoneName) << "\","
       << "\"sample_city\":\"" << escapeJson(d.sampleCityName) << "\","
       << "\"sync_structures_ok\":" << (d.syncStructuresBitStreamOk ? "true" : "false") << ","
       << "\"cgame_interface_bound\":" << (d.cgameInterfaceBound ? "true" : "false") << ","
       << "\"renderware_backend_implemented\":" << (d.renderWareBackendImplemented ? "true" : "false") << ","
       << "\"cgame_subsystems_implemented\":" << d.implementedCGameSubsystems << ","
       << "\"cgame_subsystems_total\":" << d.totalCGameSubsystems << ","
       << "\"user_game_data\":{"
       << "\"path\":\"" << escapeJson(d.userDataScan.scannedPath) << "\","
       << "\"dir_exists\":" << (d.userDataScan.directoryExists ? "true" : "false") << ","
       << "\"has_gta_dat\":" << (d.userDataScan.hasGtaDat ? "true" : "false") << ","
       << "\"has_handling_cfg\":" << (d.userDataScan.hasHandlingCfg ? "true" : "false") << ","
       << "\"has_vehicles_ide\":" << (d.userDataScan.hasVehiclesIde ? "true" : "false") << ","
       << "\"has_gta3_img\":" << (d.userDataScan.hasGta3Img ? "true" : "false") << ","
       << "\"ready\":" << (d.userDataScan.readyForRenderWareLoader ? "true" : "false")
       << "}"
       << "}";
    return os.str();
}

}  // namespace mta_port::game_android
