/*****************************************************************************
 *  mta_port_tests — Suite de tests automatisés sur les VÉRITABLES sources
 *  upstream/mtasa-blue compilées via CMake (Linux GCC/Clang + ASan/UBSan).
 *****************************************************************************/
#define MTA_CLIENT 1

#include "mta_port/android_game_backend.hpp"
#include "mta_port/client_element.hpp"
#include "mta_port/client_lua_manager.hpp"
#include "mta_port/client_resource_manager.hpp"
#include "mta_port/mta_client_session.hpp"
#include "mta_port/open_bitstream.hpp"
#include "mta_port/open_client_net.hpp"

#include <CElementArray.h>
#include <CEvents.h>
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

namespace mta_port::tests {
unsigned short StartLoopbackMtaServer();
void PulseLoopbackMtaServer();
bool VerifyLoopbackMtaServerReceived(unsigned char expectedPktId, unsigned int expectedElemId);
void StopLoopbackMtaServer();

unsigned short StartProtocolHandshakeServer();
void PulseProtocolHandshakeServer();
bool VerifyProtocolHandshakeServer(std::string& outNick, std::string& outCmd);
void StopProtocolHandshakeServer();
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
    CVector v(3.0f, 4.0f, 0.0f);
    check(std::fabs(v.Length() - 5.0f) < 1e-4f, "mtasa-blue CVector::Length() == 5.0");
    v.Normalize();
    check(std::fabs(v.fX - 0.6f) < 1e-4f && std::fabs(v.fY - 0.8f) < 1e-4f, "mtasa-blue CVector::Normalize()");

    CMatrix m(CVector(10.0f, 20.0f, 30.0f));
    check(std::fabs(m.vPos.fX - 10.0f) < 1e-4f && std::fabs(m.vPos.fZ - 30.0f) < 1e-4f,
          "mtasa-blue CMatrix position initialization");

    SString s("MTA-%d-%s", 170, "Android");
    check(s == "MTA-170-Android", "mtasa-blue SString formatting");

    CIdArray::Initialize();
    int dummyObj = 42;
    const SArrayId arrId = CIdArray::PopUniqueId(&dummyObj, EIdClass::RESOURCE);
    check(arrId != INVALID_ARRAY_ID, "mtasa-blue CIdArray::PopUniqueId()");
    check(CIdArray::FindEntry(arrId, EIdClass::RESOURCE) == &dummyObj,
          "mtasa-blue CIdArray::FindEntry() resolves pointer");
    CIdArray::PushUniqueId(&dummyObj, EIdClass::RESOURCE, arrId);
    check(CIdArray::FindEntry(arrId, EIdClass::RESOURCE) == nullptr,
          "mtasa-blue CIdArray::PushUniqueId() frees slot");

    CStringName evA("onClientRender");
    CStringName evB("onClientRender");
    CStringName evC("onVehicleEnter");
    check(evA == evB && evA != evC && evA.ToString() == "onClientRender",
          "mtasa-blue CStringName interning via vendor/lua luaS_hash");
}

void testMtaZoneNames() {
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
    CXML* xml = mta_port::game_android::GetProcessXmlInterface();
    check(xml != nullptr, "mtasa-blue Shared/XML InitXMLInterface()");
    if (!xml) return;

    auto parsed = xml->ParseString("<acl><group name=\"Admin\"><acl name=\"AdminACL\"/></group></acl>");
    check(parsed && parsed->node && parsed->node->GetTagName() == "acl",
          "mtasa-blue CXML::ParseString() parses root <acl>");

    CXMLFile* aclFile = xml->CreateXML("acl.xml", false, true);
    check(aclFile != nullptr && aclFile->Parse(), "mtasa-blue CXMLFile::Parse('acl.xml')");
    if (aclFile) {
        CXMLNode* root = aclFile->GetRootNode();
        check(root != nullptr && root->GetTagName() == "acl", "mtasa-blue acl.xml root node == <acl>");
        xml->DeleteXML(aclFile);
    }

    CXMLFile* metaFile = xml->CreateXML("resources/freeroam_rp/meta.xml", false, true);
    check(metaFile != nullptr && metaFile->Parse(), "mtasa-blue CXMLFile::Parse('resources/freeroam_rp/meta.xml')");
    if (metaFile) {
        CXMLNode* root = metaFile->GetRootNode();
        check(root != nullptr && root->FindSubNode("script", 0) != nullptr,
              "mtasa-blue meta.xml contains <script> node");
        xml->DeleteXML(metaFile);
    }
}

void testMtaLua51Vm() {
    lua_State* L = luaL_newstate(nullptr);
    check(L != nullptr, "mtasa-blue vendor/lua 5.1 luaL_newstate(nullptr)");
    if (!L) return;
    luaL_openlibs(L);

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
    mta_port::net::OpenNetBitStream bs;

    SPositionSync posOut(false);
    posOut.data.vecPosition = CVector(-1985.375f, 138.625f, 27.6875f);

    SPlayerHealthSync healthOut;
    healthOut.data.fValue = 87.0f;

    SPlayerArmorSync armorOut;
    armorOut.data.fValue = 50.0f;

    SVehicleHealthSync vehHealthOut;
    vehHealthOut.data.fValue = 975.5f;

    SIntegerSync<unsigned int, 13> modelOut(411u);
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

void testClientLogicEventsElementsAndLua51() {
    using namespace mta_port::client_logic;

    // 1. Real upstream CElementIDs + CClientEntity hierarchy
    MtaClientElementManager elems;
    elems.setRootElementId(ElementID(1u));
    CClientEntity* local = elems.ensureLocalPlayer(ElementID(42u), "CJ_Android");
    check(CElementIDs::GetElement(ElementID(1u)) == elems.rootElement(),
          "upstream CElementIDs resolves root element ID 1");
    check(CElementIDs::GetElement(ElementID(42u)) == local && local->IsChildOf(elems.rootElement()),
          "upstream CElementIDs resolves localPlayer ID 42 as child of root");

    // 2. Real upstream CEvents + MtaClientLuaManager (Lua 5.1.5 VM)
    CZoneNames zones;
    std::vector<ClientChatLine> capturedChat;
    MtaClientLuaManager luaMgr(
        elems, zones,
        [&](const ClientChatLine& line) { capturedChat.push_back(line); },
        nullptr);

    CClientEntity* resRoot = elems.createClientElement(eClientEntityType::RESOURCE, "test_client_res", elems.rootElement());
    MtaClientLuaVm* vm = luaMgr.createResourceVm("test_client_res", resRoot);
    check(vm != nullptr, "MtaClientLuaManager creates Lua 5.1.5 VM");
    if (!vm) return;

    std::string err;
    const char* clientScript = R"(
        addEvent("onCustomMobileInteraction", true)
        addEventHandler("onCustomMobileInteraction", root, function(tag)
            local z = getZoneName(2495, -1686, 13.5, false)
            local v = createElement("vehicle", "Infernus")
            setElementPosition(v, 2495, -1686, 13.5)
            setElementData(v, "zone", z)
            outputChatBox("LUA51_EVENT:" .. tag .. ":" .. getElementData(v, "zone"), 0, 255, 200)
        end)
        addEvent("onCancellableTest", false)
        addEventHandler("onCancellableTest", root, function()
            cancelEvent()
        end)
        addCommandHandler("hello", function(cmd, who)
            outputChatBox("LUA51_CMD:" .. cmd .. ":" .. tostring(who), 255, 255, 0)
        end)
    )";
    check(vm->loadScriptString(clientScript, "test_client.lua", err),
          "Lua 5.1.5 client script loaded cleanly (" + err + ")");

    const bool notCancelled = luaMgr.triggerEvent("onCustomMobileInteraction", local, {"radial_open"});
    check(notCancelled, "triggerEvent propagation from localPlayer -> root succeeds");
    check(!capturedChat.empty() && capturedChat.back().text == "LUA51_EVENT:radial_open:Ganton",
          "Lua 5.1.5 script queried real CZoneNames ('Ganton') and emitted chat");

    const bool cancelResult = luaMgr.triggerEvent("onCancellableTest", local);
    check(!cancelResult && luaMgr.events().WasEventCancelled(),
          "upstream CEvents::CancelEvent() / WasEventCancelled() cancels event cleanly");

    check(luaMgr.executeCommand("/hello Android"), "Lua 5.1.5 addCommandHandler('/hello') executed");
    check(capturedChat.size() >= 2 && capturedChat.back().text == "LUA51_CMD:hello:Android",
          "Lua 5.1.5 command handler emitted expected chat output");
}

void testRealMtaProtocolHandshakeE2E() {
    const unsigned short port = mta_port::tests::StartProtocolHandshakeServer();
    check(port > 0, "Protocol handshake server bound ephemeral UDP port");
    if (port == 0) return;

    mta_port::client_logic::MtaClientSession session;
    check(session.connect("127.0.0.1", port, "AndroidTester"),
          "MtaClientSession::connect() initiated PACKET_ID_PLAYER_JOIN");

    bool cmdSent = false;
    bool gotWelcome = false;
    bool gotCmdReply = false;
    for (int i = 0; i < 80; ++i) {
        mta_port::tests::PulseProtocolHandshakeServer();
        session.pulse();
        if (session.status() == mta_port::client_logic::MtaSessionStatus::JOINED && !cmdSent) {
            cmdSent = session.sendCommand("pingmta");
        }
        for (const auto& line : session.chatLog()) {
            if (line.text == "WELCOME:AndroidTester") gotWelcome = true;
            if (line.text == "CMD_REPLY:pingmta") gotCmdReply = true;
        }
        if (gotWelcome && gotCmdReply && session.resourceManager().findByName("nexus_probe") != nullptr) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    std::string srvNick, srvCmd;
    check(mta_port::tests::VerifyProtocolHandshakeServer(srvNick, srvCmd) &&
              srvNick == "AndroidTester" && srvCmd == "pingmta",
          "Server received full 4-step MTA handshake + PACKET_ID_COMMAND('pingmta')");
    check(session.status() == mta_port::client_logic::MtaSessionStatus::JOINED,
          "MtaClientSession reached STATUS_JOINED");
    check(session.serverName() == "Nexus-MTA Test Realm" &&
              session.localPlayerId().Value() == 42u &&
              session.rootElementId().Value() == 1u,
          "MtaClientSession decoded CPlayerJoinCompletePacket (ServerName, PlayerID=42, RootID=1)");
    check(session.resourceManager().findByName("nexus_probe") != nullptr,
          "MtaClientSession decoded PACKET_ID_RESOURCE_START ('nexus_probe')");
    check(gotWelcome && gotCmdReply,
          "MtaClientSession decoded PACKET_ID_CHAT_ECHO welcome & command reply");

    session.disconnect();
    mta_port::tests::StopProtocolHandshakeServer();
}

void testAndroidGameBackendAndDiagnostics() {
    mta_port::game_android::MtaAndroidGameBackend backend;
    CGame* basePtr = &backend;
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
    testClientLogicEventsElementsAndLua51();
    testRealMtaProtocolHandshakeE2E();
    testAndroidGameBackendAndDiagnostics();

    std::cout << "=== Résultat mta_port_tests : " << (gTestsRun - gTestsFailed)
              << "/" << gTestsRun << " réussis ===\n";
    return gTestsFailed == 0 ? 0 : 1;
}
