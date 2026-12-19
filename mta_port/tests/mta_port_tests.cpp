/*****************************************************************************
 *  mta_port_tests — Suite de tests automatisés sur les VÉRITABLES sources
 *  upstream/mtasa-blue compilées via CMake (Linux GCC/Clang + ASan/UBSan).
 *****************************************************************************/
#define MTA_CLIENT 1

#include "mta_port/android_game_backend.hpp"
#include "mta_port/open_bitstream.hpp"
#include "mta_port/open_client_net.hpp"

#include <CIdArray.h>
#include <CMatrix.h>
#include <CStringName.h>
#include <CVector.h>
#include <CZoneNames.h>
#include <net/Packets.h>
#include <net/SyncStructures.h>
#include <xml/CXML.h>
#include <xml/CXMLFile.h>
#include <xml/CXMLNode.h>

extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <string>
#include <thread>

extern "C" CXML* InitXMLInterface(const char* szSaveFlagDirectory);

namespace mta_port::tests {
unsigned short StartLoopbackMtaServer();
void PulseLoopbackMtaServer();
bool VerifyLoopbackMtaServerReceived(unsigned char expectedPktId, unsigned int expectedElemId);
void StopLoopbackMtaServer();
}  // namespace mta_port::tests

namespace {

int gTestsRun = 0;
int gTestsFailed = 0;

void check(bool cond, const std::string& label) {
    ++gTestsRun;
    if (!cond) {
        ++gTestsFailed;
        std::cerr << "[FAIL] " << label << "\n";
    } else {
        std::cout << "[PASS] " << label << "\n";
    }
}

struct ClientEchoState {
    int replies{0};
    unsigned char lastPacketId{0};
    unsigned int elemId{0};
    float x{0.0f}, y{0.0f}, z{0.0f};
};

ClientEchoState gClientEchoState{};

bool OnClientPacket(unsigned char ucPacketID, NetBitStreamInterface& bitStream) {
    gClientEchoState.replies += 1;
    gClientEchoState.lastPacketId = ucPacketID;
    ElementID id;
    if (bitStream.Read(id) &&
        bitStream.Read(gClientEchoState.x) &&
        bitStream.Read(gClientEchoState.y) &&
        bitStream.Read(gClientEchoState.z)) {
        gClientEchoState.elemId = id.Value();
    }
    return true;
}

void testMtaSharedMathAndCore() {
    // Real upstream/mtasa-blue/Shared/sdk/CVector.h & CMatrix.h
    CVector v(3.0f, 4.0f, 0.0f);
    check(std::fabs(v.Length() - 5.0f) < 1e-4f, "mtasa-blue CVector::Length() == 5.0");
    v.Normalize();
    check(std::fabs(v.fX - 0.6f) < 1e-4f && std::fabs(v.fY - 0.8f) < 1e-4f, "mtasa-blue CVector::Normalize()");

    CMatrix m(CVector(10.0f, 20.0f, 30.0f));
    check(std::fabs(m.vPos.fX - 10.0f) < 1e-4f && std::fabs(m.vPos.fZ - 30.0f) < 1e-4f,
          "mtasa-blue CMatrix position initialization");

    // Real upstream/mtasa-blue/Shared/sdk/SString.h
    SString s("MTA-%d-%s", 170, "Android");
    check(s == "MTA-170-Android", "mtasa-blue SString formatting");

    // Real upstream/mtasa-blue/Shared/mods/deathmatch/logic/CIdArray.cpp
    CIdArray::Initialize();
    int dummyObj = 42;
    const SArrayId arrId = CIdArray::PopUniqueId(&dummyObj, EIdClass::RESOURCE);
    check(arrId != INVALID_ARRAY_ID, "mtasa-blue CIdArray::PopUniqueId()");
    check(CIdArray::FindEntry(arrId, EIdClass::RESOURCE) == &dummyObj,
          "mtasa-blue CIdArray::FindEntry() resolves pointer");
    CIdArray::PushUniqueId(&dummyObj, EIdClass::RESOURCE, arrId);
    check(CIdArray::FindEntry(arrId, EIdClass::RESOURCE) == nullptr,
          "mtasa-blue CIdArray::PushUniqueId() frees slot");

    // Real upstream/mtasa-blue/Shared/mods/deathmatch/logic/CStringName.cpp (uses MTA Lua 5.1 luaS_hash!)
    CStringName evA("onClientRender");
    CStringName evB("onClientRender");
    CStringName evC("onVehicleEnter");
    check(evA == evB && evA != evC && evA.ToString() == "onClientRender",
          "mtasa-blue CStringName interning via vendor/lua luaS_hash");
}

void testMtaZoneNames() {
    // Real upstream/mtasa-blue/Shared/mods/deathmatch/logic/CZoneNames.cpp (San Andreas R-Tree)
    CZoneNames zones;
    const CVector groveStreet(2495.0f, -1686.0f, 13.5f);
    const std::string ganton = zones.GetZoneName(groveStreet);
    const std::string ls = zones.GetCityName(groveStreet);
    check(ganton == "Ganton", "mtasa-blue CZoneNames::GetZoneName(Grove St) == Ganton");
    check(ls == "Los Santos", "mtasa-blue CZoneNames::GetCityName(Grove St) == Los Santos");

    const CVector sfFinancial(-1800.0f, 950.0f, 25.0f);
    check(std::string(zones.GetCityName(sfFinancial)) == "San Fierro",
          "mtasa-blue CZoneNames::GetCityName(Financial) == San Fierro");
}

void testMtaXmlModule() {
    // Real upstream/mtasa-blue/Shared/XML/ + vendor/tinyxml2
    CXML* xml = mta_port::game_android::GetProcessXmlInterface();
    check(xml != nullptr, "mtasa-blue Shared/XML InitXMLInterface()");
    if (!xml) return;

    // 1. Parse in-memory XML string
    auto parsed = xml->ParseString("<acl><group name=\"Admin\"><acl name=\"AdminACL\"/></group></acl>");
    check(parsed && parsed->node && parsed->node->GetTagName() == "acl",
          "mtasa-blue CXML::ParseString() parses root <acl>");

    // 2. Parse actual repository acl.xml and resources/core_vehicles/meta.xml on disk
    CXMLFile* aclFile = xml->CreateXML("acl.xml", false, true);
    check(aclFile != nullptr && aclFile->Parse(), "mtasa-blue CXMLFile::Parse('acl.xml')");
    if (aclFile) {
        CXMLNode* root = aclFile->GetRootNode();
        check(root != nullptr && root->GetTagName() == "acl", "mtasa-blue acl.xml root node == <acl>");
        xml->DeleteXML(aclFile);
    }

    CXMLFile* metaFile = xml->CreateXML("resources/core_vehicles/meta.xml", false, true);
    check(metaFile != nullptr && metaFile->Parse(), "mtasa-blue CXMLFile::Parse('resources/core_vehicles/meta.xml')");
    if (metaFile) {
        CXMLNode* root = metaFile->GetRootNode();
        check(root != nullptr && root->FindSubNode("script", 0) != nullptr,
              "mtasa-blue meta.xml contains <script> node");
        xml->DeleteXML(metaFile);
    }
}

void testMtaLua51Vm() {
    // Real upstream/mtasa-blue/vendor/lua (Lua 5.1.5 VM — signature MTA luaL_newstate(void* mtasaowner))
    lua_State* L = luaL_newstate(nullptr);
    check(L != nullptr, "mtasa-blue vendor/lua 5.1 luaL_newstate()");
    if (!L) return;
    luaL_openlibs(L);

    // Lua 5.1-specific features relied upon by MTA scripts (unpack, setfenv, loadstring)
    const char* script =
        "local env = { base = 100, unpack = unpack }\n"
        "local fn = loadstring('local a, b = unpack({15, 27}); return base + a + b')\n"
        "setfenv(fn, env)\n"
        "return fn()\n";
    const int rc = luaL_dostring(L, script);
    check(rc == 0 && lua_isnumber(L, -1) && static_cast<int>(lua_tonumber(L, -1)) == 142,
          "mtasa-blue Lua 5.1 VM executes loadstring + setfenv + unpack == 142");
    lua_close(L);
}

void testMtaSyncStructuresBitStream() {
    // Real upstream/mtasa-blue/Shared/sdk/net/SyncStructures.h via our GPLv3 OpenNetBitStream
    mta_port::net::OpenNetBitStream bs;

    SPositionSync posOut(false);  // Fixed-point SFloatSync<14, 10> + float Z
    posOut.data.vecPosition = CVector(-1985.375f, 138.625f, 27.6875f);

    SPlayerHealthSync healthOut;
    healthOut.data.fValue = 87.0f;

    SPlayerArmorSync armorOut;
    armorOut.data.fValue = 50.0f;

    SVehicleHealthSync vehHealthOut;
    vehHealthOut.data.fValue = 975.5f;

    SIntegerSync<unsigned int, 13> modelOut(411u);  // Infernus model ID 411
    const ElementID elemOut(12345u);

    bs.Write(&posOut);
    bs.Write(&healthOut);
    bs.Write(&armorOut);
    bs.Write(&vehHealthOut);
    bs.Write(&modelOut);
    bs.Write(elemOut);
    bs.WriteStr("ViceMiamiRP");

    check(bs.GetNumberOfBitsUsed() > 0 && bs.GetNumberOfBytesUsed() > 0,
          "OpenNetBitStream packed real MTA SyncStructures");

    bs.ResetReadPointer();

    SPositionSync posIn(false);
    SPlayerHealthSync healthIn;
    SPlayerArmorSync armorIn;
    SVehicleHealthSync vehHealthIn;
    SIntegerSync<unsigned int, 13> modelIn;
    ElementID elemIn;
    std::string serverTag;

    check(bs.Read(&posIn), "Read SPositionSync (SFloatSync<14,10>)");
    check(bs.Read(&healthIn), "Read SPlayerHealthSync (8 bits)");
    check(bs.Read(&armorIn), "Read SPlayerArmorSync (8 bits)");
    check(bs.Read(&vehHealthIn), "Read SVehicleHealthSync (15 unaligned bits)");
    check(bs.Read(&modelIn), "Read SIntegerSync<uint, 13> (vehicle model 411)");
    check(bs.Read(elemIn), "Read ElementID (17 unaligned bits)");
    check(bs.ReadStr(serverTag), "ReadStr variable-length MTA string");

    check(std::fabs(posIn.data.vecPosition.fX - (-1985.375f)) < 0.01f &&
              std::fabs(posIn.data.vecPosition.fY - 138.625f) < 0.01f &&
              std::fabs(posIn.data.vecPosition.fZ - 27.6875f) < 0.001f,
          "SPositionSync roundtrip matches within fixed-point precision");
    check(std::fabs(healthIn.data.fValue - 87.0f) < 1.1f, "SPlayerHealthSync roundtrip == 87");
    check(std::fabs(armorIn.data.fValue - 50.0f) < 0.6f, "SPlayerArmorSync roundtrip == 50");
    check(std::fabs(vehHealthIn.data.fValue - 975.5f) < 1.0f, "SVehicleHealthSync roundtrip == 975.5");
    check(static_cast<unsigned int>(modelIn) == 411u, "Vehicle model 411 (Infernus) bit-exact roundtrip");
    check(elemIn.Value() == 12345u, "ElementID 12345 (17-bit) bit-exact roundtrip");
    check(serverTag == "ViceMiamiRP", "NetBitStreamInterface::WriteStr/ReadStr roundtrip");
}

void testOpenNetUdpLoopback() {
    const unsigned short port = mta_port::tests::StartLoopbackMtaServer();
    check(port > 0, "OpenMtaServerNet (CNetServer) bound ephemeral UDP port");
    if (port == 0) return;

    gClientEchoState = {};
    mta_port::net::OpenMtaClientNet clientNet;
    clientNet.RegisterPacketHandler(&OnClientPacket);
    check(clientNet.StartNetwork("127.0.0.1", port), "OpenMtaClientNet (CNet) connected to loopback server");

    NetBitStreamInterface* bs = clientNet.AllocateNetBitStream();
    check(bs != nullptr, "CNet::AllocateNetBitStream()");
    if (bs) {
        const ElementID playerElem(777u);
        bs->Write(playerElem);
        bs->Write(2495.0f);
        bs->Write(-1686.0f);
        bs->Write(13.5f);

        const bool sent = clientNet.SendPacket(
            static_cast<unsigned char>(PACKET_ID_PLAYER_PURESYNC),
            bs,
            PACKET_PRIORITY_HIGH,
            PACKET_RELIABILITY_RELIABLE_ORDERED);
        check(sent, "CNet::SendPacket(PACKET_ID_PLAYER_PURESYNC) over UDP");
        clientNet.DeallocateNetBitStream(bs);
    }

    for (int i = 0; i < 40 && gClientEchoState.replies == 0; ++i) {
        mta_port::tests::PulseLoopbackMtaServer();
        clientNet.DoPulse();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    check(mta_port::tests::VerifyLoopbackMtaServerReceived(
              static_cast<unsigned char>(PACKET_ID_PLAYER_PURESYNC), 777u),
          "CNetServer received PACKET_ID_PLAYER_PURESYNC with ElementID 777");
    check(gClientEchoState.replies >= 1 &&
              gClientEchoState.lastPacketId == static_cast<unsigned char>(PACKET_ID_RETURN_SYNC) &&
              gClientEchoState.elemId == 777u &&
              std::fabs(gClientEchoState.x - 2495.0f) < 0.01f,
          "CNet received PACKET_ID_RETURN_SYNC echo over real UDP loopback");

    clientNet.StopNetwork();
    mta_port::tests::StopLoopbackMtaServer();
}

void testAndroidGameBackendAndDiagnostics() {
    mta_port::game_android::MtaAndroidGameBackend backend;
    CGame* basePtr = &backend;  // Proves full polymorphism with upstream/mtasa-blue/Client/sdk/game/CGame.h
    basePtr->Initialize();
    basePtr->SetGravity(0.0085f);
    check(std::fabs(basePtr->GetGravity() - 0.0085f) < 1e-6f,
          "MtaAndroidGameBackend implements upstream CGame::SetGravity/GetGravity");

    const auto diag = backend.runSelfDiagnostics("/nonexistent/user/gtasa");
    check(diag.xmlEngineOk, "MtaAndroidGameBackend diag: Shared/XML OK");
    check(diag.lua51VmOk, "MtaAndroidGameBackend diag: vendor/lua 5.1 OK");
    check(diag.zoneNamesOk && diag.sampleZoneName == "Ganton",
          "MtaAndroidGameBackend diag: CZoneNames OK (Ganton / Los Santos)");
    check(diag.syncStructuresBitStreamOk, "MtaAndroidGameBackend diag: SyncStructures BitStream OK");
    check(diag.cgameInterfaceBound && !diag.renderWareBackendImplemented,
          "MtaAndroidGameBackend diag honestly reports RenderWare backend pending");
    check(!diag.userDataScan.readyForRenderWareLoader,
          "User game data scanner detects absent external GTA:SA files honestly");

    const std::string json = backend.buildDiagnosticsJson("/nonexistent/user/gtasa");
    check(json.find("\"sample_zone\":\"Ganton\"") != std::string::npos &&
              json.find("\"renderware_backend_implemented\":false") != std::string::npos,
          "Diagnostics JSON serialized cleanly");
    std::cout << "[INFO] MTA-Android Diagnostics JSON: " << json << "\n";
}

}  // namespace

int main() {
    std::cout << "=== Suite de Tests Portage Réel upstream/mtasa-blue ===\n";
    testMtaSharedMathAndCore();
    testMtaZoneNames();
    testMtaXmlModule();
    testMtaLua51Vm();
    testMtaSyncStructuresBitStream();
    testOpenNetUdpLoopback();
    testAndroidGameBackendAndDiagnostics();

    std::cout << "=== Résultat mta_port_tests : " << (gTestsRun - gTestsFailed)
              << "/" << gTestsRun << " réussis ===\n";
    return gTestsFailed == 0 ? 0 : 1;
}
