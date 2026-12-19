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
#include "mta_port/ifp_loader.hpp"
#include "mta_port/rw_world_streamer.hpp"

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
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace mta_port::tests {
unsigned short StartLoopbackMtaServer();
void PulseLoopbackMtaServer();
bool VerifyLoopbackMtaServerReceived(unsigned char expectedPktId, unsigned int expectedElemId);
void StopLoopbackMtaServer();

unsigned short StartProtocolHandshakeServer();
void PulseProtocolHandshakeServer();
bool VerifyProtocolHandshakeServer(std::string& outNick, std::string& outCmd);
bool VerifyProtocolSyncAndEventsServer(
    unsigned char& outTimeCtx,
    float& outX,
    float& outY,
    float& outZ,
    std::string& outEvName,
    unsigned int& outEvSrcId,
    std::string& outEvArg0);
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
    bool syncAndEventSent = false;
    bool gotWelcome = false;
    bool gotCmdReply = false;
    bool gotLuaEvtAck = false;
    bool gotVehicle411 = false;
    bool gotServerLuaEvent = false;
    bool gotSpawnPoint = false;
    for (int i = 0; i < 120; ++i) {
        mta_port::tests::PulseProtocolHandshakeServer();
        session.pulse();
        if (session.status() == mta_port::client_logic::MtaSessionStatus::JOINED && !cmdSent) {
            cmdSent = session.sendCommand("pingmta");
        }
        const auto sp = session.consumePendingSpawnPoint();
        if (sp.valid && std::fabs(sp.x - 2495.0f) < 0.5f && std::fabs(sp.y + 1686.0f) < 0.5f) {
            gotSpawnPoint = true;
        }
        if (!gotVehicle411) {
            for (const auto& e : session.syncedWorldEntities()) {
                if (e.elementId == 200u && e.type == eClientEntityType::VEHICLE &&
                    e.modelId == 411u && e.colorR == 220u && e.colorG == 40u && e.colorB == 60u &&
                    std::fabs(e.x - 2492.0f) < 0.2f && std::fabs(e.y + 1675.0f) < 0.2f) {
                    gotVehicle411 = true;
                    break;
                }
            }
        }
        if (!gotServerLuaEvent) {
            for (const auto& ev : session.recentLuaEvents()) {
                if (ev.eventName == "onNexusServerReady" && ev.args.size() == 2u &&
                    ev.args[0] == "GroveStreetRP" && ev.args[1] == "411") {
                    gotServerLuaEvent = true;
                    break;
                }
            }
        }
        if (gotSpawnPoint && gotVehicle411 && !syncAndEventSent) {
            session.sendPlayerPureSync(2498.0f, -1680.0f, 14.0f, 0.5f);
            session.sendServerEvent("onNexusRadialAction", ElementID(200u), {"veh_lock", "411"});
            syncAndEventSent = true;
        }
        for (const auto& line : session.chatLog()) {
            if (line.text == "WELCOME:AndroidTester") gotWelcome = true;
            if (line.text == "CMD_REPLY:pingmta") gotCmdReply = true;
            if (line.text == "LUA_EVT_ACK:onNexusRadialAction:veh_lock") gotLuaEvtAck = true;
        }
        if (gotWelcome && gotCmdReply && gotLuaEvtAck && gotServerLuaEvent &&
            session.elements().findById(ElementID(200u)) == nullptr &&
            session.resourceManager().findByName("nexus_probe") != nullptr) {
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
    check(gotSpawnPoint && session.localSyncTimeContext() == 3u,
          "MtaClientSession decoded PACKET_ID_PLAYER_SPAWN (pos + syncTimeContext=3)");
    check(gotVehicle411,
          "MtaClientSession decoded multi-entity PACKET_ID_ENTITY_ADD (DUMMY + Infernus 411 RGB)");
    check(gotServerLuaEvent,
          "MtaClientSession decoded server->client PACKET_ID_LUA_EVENT ('onNexusServerReady')");

    unsigned char srvTimeCtx = 0;
    float srvX = 0.0f, srvY = 0.0f, srvZ = 0.0f;
    std::string srvEvName, srvEvArg0;
    unsigned int srvEvSrc = 0;
    check(mta_port::tests::VerifyProtocolSyncAndEventsServer(
              srvTimeCtx, srvX, srvY, srvZ, srvEvName, srvEvSrc, srvEvArg0) &&
              srvTimeCtx == 3u && std::fabs(srvX - 2498.0f) < 0.1f &&
              std::fabs(srvY + 1680.0f) < 0.1f && std::fabs(srvZ - 14.0f) < 0.1f &&
              srvEvName == "onNexusRadialAction" && srvEvSrc == 200u && srvEvArg0 == "veh_lock",
          "Server decoded client PACKET_ID_PLAYER_PURESYNC + PACKET_ID_LUA_EVENT('onNexusRadialAction')");
    check(gotLuaEvtAck && session.elements().findById(ElementID(200u)) == nullptr &&
              session.stats().entitiesRemoved >= 1u,
          "MtaClientSession decoded PACKET_ID_ENTITY_REMOVE and removed vehicle #200 cleanly");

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

// --- Helpers binaires synthétiques (0 % asset Rockstar) pour tester RenderWare sous ASan/UBSan ---
void appendU32(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 16u) & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 24u) & 0xFFu));
}

void appendU16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v & 0xFFu));
    b.push_back(static_cast<uint8_t>((v >> 8u) & 0xFFu));
}

void appendF32(std::vector<uint8_t>& b, float f) {
    uint32_t bits = 0;
    std::memcpy(&bits, &f, sizeof(bits));
    appendU32(b, bits);
}

std::vector<uint8_t> wrapRwChunk(uint32_t type, const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> out;
    out.reserve(12u + payload.size());
    appendU32(out, type);
    appendU32(out, static_cast<uint32_t>(payload.size()));
    appendU32(out, 0x1803FFFFu);  // RenderWare 3.6.0.3 (GTA:SA)
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

std::vector<uint8_t> buildSyntheticMobileNativeDff(const std::string& texName) {
    // FrameList (1 frame identité)
    std::vector<uint8_t> frameStruct;
    appendU32(frameStruct, 1u);
    const float idRot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    for (float r : idRot) appendF32(frameStruct, r);
    appendF32(frameStruct, 0.0f); appendF32(frameStruct, 0.0f); appendF32(frameStruct, 0.0f);
    appendU32(frameStruct, 0xFFFFFFFFu);  // parent = -1
    appendU32(frameStruct, 0u);
    auto frameList = wrapRwChunk(0x000Eu, wrapRwChunk(0x0001u, frameStruct));

    // MaterialList -> Material -> Texture -> String(texName)
    std::vector<uint8_t> texStrBytes(texName.begin(), texName.end());
    texStrBytes.push_back(0);
    while ((texStrBytes.size() & 3u) != 0u) texStrBytes.push_back(0);
    auto texChunk = wrapRwChunk(0x0006u, wrapRwChunk(0x0002u, texStrBytes));

    std::vector<uint8_t> matStruct;
    appendU32(matStruct, 0u);  // flags
    matStruct.push_back(255u); matStruct.push_back(255u); matStruct.push_back(255u); matStruct.push_back(255u);
    appendU32(matStruct, 0u); appendU32(matStruct, 1u);  // unused, isTextured
    appendF32(matStruct, 1.0f); appendF32(matStruct, 1.0f); appendF32(matStruct, 1.0f);
    std::vector<uint8_t> matBody = wrapRwChunk(0x0001u, matStruct);
    matBody.insert(matBody.end(), texChunk.begin(), texChunk.end());
    auto matChunk = wrapRwChunk(0x0007u, matBody);

    std::vector<uint8_t> mlStruct;
    appendU32(mlStruct, 1u); appendU32(mlStruct, 0xFFFFFFFFu);
    std::vector<uint8_t> mlBody = wrapRwChunk(0x0001u, mlStruct);
    mlBody.insert(mlBody.end(), matChunk.begin(), matChunk.end());
    auto matList = wrapRwChunk(0x0008u, mlBody);

    // Geometry Struct (Mobile Native flag 0x01000000, 2 tris, 4 verts)
    std::vector<uint8_t> gStruct;
    appendU32(gStruct, 0x01010037u);  // rpGEOMETRYNATIVE
    appendU32(gStruct, 2u);
    appendU32(gStruct, 4u);
    appendU32(gStruct, 1u);
    appendF32(gStruct, 0.0f); appendF32(gStruct, 0.0f); appendF32(gStruct, 0.0f); appendF32(gStruct, 2.0f);
    appendU32(gStruct, 0u); appendU32(gStruct, 0u);

    // Native Data PLG (0x0510) : 3 attribs (Pos f3, UV s16x2, Norm i8x3), stride = 20
    std::vector<uint8_t> nd;
    appendU32(nd, 3u);
    // attrib 0: usage=0, dataType=0(float), norm=0, comp=3, stride=20, offset=0
    appendU32(nd, 0u); appendU32(nd, 0u); appendU32(nd, 0u); appendU32(nd, 3u); appendU32(nd, 20u); appendU32(nd, 0u);
    // attrib 1: usage=1(UV), dataType=3(int16), norm=0, comp=2, stride=20, offset=12
    appendU32(nd, 1u); appendU32(nd, 3u); appendU32(nd, 0u); appendU32(nd, 2u); appendU32(nd, 20u); appendU32(nd, 12u);
    // attrib 2: usage=2(Norm), dataType=1(int8), norm=1, comp=3, stride=20, offset=16
    appendU32(nd, 2u); appendU32(nd, 1u); appendU32(nd, 1u); appendU32(nd, 3u); appendU32(nd, 20u); appendU32(nd, 16u);

    const float vpos[4][3] = {{0, 0, 0}, {2, 0, 0}, {0, 2, 0}, {2, 2, 0}};
    const int16_t vuv[4][2] = {{0, 0}, {512, 0}, {0, 512}, {512, 512}};
    for (int i = 0; i < 4; ++i) {
        appendF32(nd, vpos[i][0]); appendF32(nd, vpos[i][1]); appendF32(nd, vpos[i][2]);
        appendU16(nd, static_cast<uint16_t>(vuv[i][0]));
        appendU16(nd, static_cast<uint16_t>(vuv[i][1]));
        nd.push_back(0u); nd.push_back(0u); nd.push_back(127u); nd.push_back(0u);
    }

    // BinMesh PLG (0x050E) : flags=1 (tristrip), 1 split, 4 uint16 indices -> 2 triangles
    std::vector<uint8_t> bm;
    appendU32(bm, 1u); appendU32(bm, 1u); appendU32(bm, 4u);
    appendU32(bm, 4u); appendU32(bm, 0u);
    appendU16(bm, 0u); appendU16(bm, 1u); appendU16(bm, 2u); appendU16(bm, 3u);

    std::vector<uint8_t> extBody = wrapRwChunk(0x050Eu, bm);
    auto ndChunk = wrapRwChunk(0x0510u, nd);
    extBody.insert(extBody.end(), ndChunk.begin(), ndChunk.end());

    std::vector<uint8_t> gBody = wrapRwChunk(0x0001u, gStruct);
    gBody.insert(gBody.end(), matList.begin(), matList.end());
    auto gExt = wrapRwChunk(0x0003u, extBody);
    gBody.insert(gBody.end(), gExt.begin(), gExt.end());
    auto geomChunk = wrapRwChunk(0x000Fu, gBody);

    std::vector<uint8_t> glStruct;
    appendU32(glStruct, 1u);
    std::vector<uint8_t> glBody = wrapRwChunk(0x0001u, glStruct);
    glBody.insert(glBody.end(), geomChunk.begin(), geomChunk.end());
    auto geomList = wrapRwChunk(0x001Au, glBody);

    std::vector<uint8_t> atStruct;
    appendU32(atStruct, 0u); appendU32(atStruct, 0u); appendU32(atStruct, 5u); appendU32(atStruct, 0u);
    auto atomic = wrapRwChunk(0x0014u, wrapRwChunk(0x0001u, atStruct));

    std::vector<uint8_t> clStruct;
    appendU32(clStruct, 1u); appendU32(clStruct, 0u); appendU32(clStruct, 0u);
    std::vector<uint8_t> clumpBody = wrapRwChunk(0x0001u, clStruct);
    clumpBody.insert(clumpBody.end(), frameList.begin(), frameList.end());
    clumpBody.insert(clumpBody.end(), geomList.begin(), geomList.end());
    clumpBody.insert(clumpBody.end(), atomic.begin(), atomic.end());
    return wrapRwChunk(0x0010u, clumpBody);
}

std::vector<uint8_t> buildSyntheticPcDff() {
    // Geometry Struct standard PC (3 verts, 1 tri, UV + positions)
    std::vector<uint8_t> gStruct;
    appendU32(gStruct, 0x00010006u);  // textured + positions, 1 tex set
    appendU32(gStruct, 1u);           // numTris
    appendU32(gStruct, 3u);           // numVerts
    appendU32(gStruct, 1u);           // numMorphs
    // UVs (3 * 8 bytes)
    appendF32(gStruct, 0.0f); appendF32(gStruct, 0.0f);
    appendF32(gStruct, 1.0f); appendF32(gStruct, 0.0f);
    appendF32(gStruct, 0.5f); appendF32(gStruct, 1.0f);
    // 1 triangle (v2, v1, matId, v3)
    appendU16(gStruct, 1u); appendU16(gStruct, 0u); appendU16(gStruct, 0u); appendU16(gStruct, 2u);
    // bounding sphere + hasPos=1 + hasNorm=0
    appendF32(gStruct, 0.0f); appendF32(gStruct, 0.0f); appendF32(gStruct, 0.0f); appendF32(gStruct, 1.5f);
    appendU32(gStruct, 1u); appendU32(gStruct, 0u);
    // 3 vertex positions
    appendF32(gStruct, 0.0f); appendF32(gStruct, 0.0f); appendF32(gStruct, 0.0f);
    appendF32(gStruct, 1.0f); appendF32(gStruct, 0.0f); appendF32(gStruct, 0.0f);
    appendF32(gStruct, 0.0f); appendF32(gStruct, 1.0f); appendF32(gStruct, 1.0f);

    std::vector<uint8_t> mlStruct;
    appendU32(mlStruct, 0u);
    std::vector<uint8_t> gBody = wrapRwChunk(0x0001u, gStruct);
    auto ml = wrapRwChunk(0x0008u, wrapRwChunk(0x0001u, mlStruct));
    gBody.insert(gBody.end(), ml.begin(), ml.end());
    auto geomChunk = wrapRwChunk(0x000Fu, gBody);

    std::vector<uint8_t> glStruct;
    appendU32(glStruct, 1u);
    std::vector<uint8_t> glBody = wrapRwChunk(0x0001u, glStruct);
    glBody.insert(glBody.end(), geomChunk.begin(), geomChunk.end());
    auto geomList = wrapRwChunk(0x001Au, glBody);

    std::vector<uint8_t> clStruct;
    appendU32(clStruct, 0u); appendU32(clStruct, 0u); appendU32(clStruct, 0u);
    std::vector<uint8_t> clumpBody = wrapRwChunk(0x0001u, clStruct);
    clumpBody.insert(clumpBody.end(), geomList.begin(), geomList.end());
    return wrapRwChunk(0x0010u, clumpBody);
}

void testRenderWareParsersAndStreamer() {
    namespace fs = std::filesystem;
    const fs::path tmpRoot = fs::temp_directory_path() / "nexus_rw_unit_test_sandbox";
    std::error_code ec;
    fs::remove_all(tmpRoot, ec);

    const fs::path filesDir = tmpRoot / "files";
    fs::create_directories(filesDir / "data" / "maps" / "la");
    fs::create_directories(filesDir / "texdb" / "gta3");

    // 1. data/gta.dat + handling.cfg + vehicles.ide (casse Windows mixte volontaire !)
    {
        std::ofstream f(filesDir / "data" / "gta.dat");
        f << "IDE DATA\\MAPS\\LA\\LAe2.IDE\n";
        f << "IPL DATA\\MAPS\\LA\\LAe2.IPL\n";
    }
    { std::ofstream f(filesDir / "data" / "handling.cfg"); f << "; synthetic\n"; }
    {
        std::ofstream f(filesDir / "data" / "vehicles.ide");
        f << "cars\n411, test_pc_prop, generic, car, INFERNUS, INFERNU, null, executive, 5, 0, 0, -1, 0.7, 0.7, 0\nend\n";
    }
    {
        std::ofstream f(filesDir / "data" / "maps" / "la" / "lae2.ide");
        f << "objs\n17697, test_mobile_house, synthetic_txd, 150, 0\nend\n";
    }
    {
        std::ofstream f(filesDir / "data" / "maps" / "la" / "lae2.ipl");
        f << "inst\n411, test_pc_prop, 0, 2500.0, -1680.0, 13.5, 0.0, 0.0, 0.0, 1.0, -1\nend\n";
    }

    // 2. Archive IMG v2 (VER2) avec : Mobile Native DFF + PC DFF + Binary IPL ("bnry")
    const auto mobDff = buildSyntheticMobileNativeDff("synthetic_wall");
    const auto bushDff = buildSyntheticMobileNativeDff("sm_agave_1");
    const auto palmDff = buildSyntheticMobileNativeDff("palm_bark");
    const auto pcDff = buildSyntheticPcDff();
    std::vector<uint8_t> binIpl;
    binIpl.insert(binIpl.end(), {'b', 'n', 'r', 'y'});
    appendU32(binIpl, 1u);  // numInstances
    for (int i = 0; i < 5; ++i) appendU32(binIpl, 0u);
    appendU32(binIpl, 76u); // instOffset
    while (binIpl.size() < 76u) binIpl.push_back(0u);
    // 1 instance à Grove Street (2495, -1686, 13.5)
    appendF32(binIpl, 2495.0f); appendF32(binIpl, -1686.0f); appendF32(binIpl, 13.5f);
    appendF32(binIpl, 0.0f); appendF32(binIpl, 0.0f); appendF32(binIpl, 0.0f); appendF32(binIpl, 1.0f);
    appendU32(binIpl, 17697u); appendU32(binIpl, 0u); appendU32(binIpl, 0xFFFFFFFFu);

    struct EntryBlob { std::string name; std::vector<uint8_t> bytes; };
    std::vector<EntryBlob> imgBlobs = {
        {"test_mobile_house.dff", mobDff},
        {"sm_agave_1.dff", bushDff},
        {"veg_palm01.dff", palmDff},
        {"test_pc_prop.dff", pcDff},
        {"lae2_stream0.ipl", binIpl}
    };
    {
        std::vector<uint8_t> imgOut;
        imgOut.insert(imgOut.end(), {'V', 'E', 'R', '2'});
        appendU32(imgOut, static_cast<uint32_t>(imgBlobs.size()));
        uint32_t curSector = 1u;  // répertoire 8 + 3*32 = 104 octets -> secteur 0, données dès secteur 1
        for (const auto& eb : imgBlobs) {
            const uint16_t secs = static_cast<uint16_t>((eb.bytes.size() + 2047u) / 2048u);
            appendU32(imgOut, curSector);
            appendU16(imgOut, secs);
            appendU16(imgOut, 0u);
            for (std::size_t k = 0; k < 24u; ++k) {
                imgOut.push_back(k < eb.name.size() ? static_cast<uint8_t>(eb.name[k]) : 0u);
            }
            curSector += secs;
        }
        imgOut.resize(2048u, 0u);
        for (const auto& eb : imgBlobs) {
            imgOut.insert(imgOut.end(), eb.bytes.begin(), eb.bytes.end());
            const std::size_t pad = (2048u - (imgOut.size() % 2048u)) % 2048u;
            imgOut.insert(imgOut.end(), pad, 0u);
        }
        std::ofstream f(filesDir / "texdb" / "gta3.img", std::ios::binary);
        f.write(reinterpret_cast<const char*>(imgOut.data()), static_cast<std::streamsize>(imgOut.size()));
    }

    // 3. Mobile TexDB : tex1 brute DXT1 rouge (4x4), tex2 RLE DXT1 verte (8x8), tex3 alias affiliate=compressed_rle
    {
        std::vector<uint8_t> dat;
        const uint32_t off1 = 0u;
        // tex1: 4x4 DXT1 RGB (0x83F0), comp=0, rouge pur RGB565=0xF800
        appendU32(dat, 0x83F00001u);
        appendU32(dat, (4u << 16u) | 4u);
        appendU32(dat, 12u);  // 4 (marker) + 8 (1 bloc DXT1)
        appendU32(dat, 0u);   // non compressé
        appendU16(dat, 0xF800u); appendU16(dat, 0xF800u); appendU32(dat, 0u);

        const uint32_t off2 = static_cast<uint32_t>(dat.size());
        // tex2: 8x8 DXT1 RGB (0x83F0), comp=1 (RLE marker=0x01), 4 blocs verts RGB565=0x07E0 compressés en 1 run!
        appendU32(dat, 0x83F00002u);
        appendU32(dat, (8u << 16u) | 8u);
        appendU32(dat, 4u + 2u + 8u);  // marker(4) + [0x01, 0x04, 8-byte green block]
        appendU32(dat, 1u);            // RLE marker = 1
        dat.push_back(0x01u);
        dat.push_back(0x04u);          // répéter 4 fois (= 8x8)
        appendU16(dat, 0x07E0u); appendU16(dat, 0x07E0u); appendU32(dat, 0u);

        std::ofstream datFs(filesDir / "texdb" / "gta3" / "gta3.dxt.dat", std::ios::binary);
        datFs.write(reinterpret_cast<const char*>(dat.data()), static_cast<std::streamsize>(dat.size()));

        std::vector<uint8_t> toc;
        appendU32(toc, static_cast<uint32_t>(dat.size())); // line 0: cat=0
        appendU32(toc, off1);                              // line 1: real_brick
        appendU32(toc, off2);                              // line 2: compressed_rle
        appendU32(toc, 0xFFFFFFFFu);                       // line 3: synthetic_wall (affiliate)
        std::ofstream tocFs(filesDir / "texdb" / "gta3" / "gta3.dxt.toc", std::ios::binary);
        tocFs.write(reinterpret_cast<const char*>(toc.data()), static_cast<std::streamsize>(toc.size()));

        std::ofstream txtFs(filesDir / "texdb" / "gta3" / "gta3.txt");
        txtFs << "cat=0 name=Default\n";
        txtFs << "\"real_brick\" width=4 height=4\n";
        txtFs << "\"compressed_rle\" width=8 height=8\n";
        txtFs << "\"synthetic_wall\" \"affiliate=compressed_rle\"\n";
    }

    // 4. Vérifications complètes du streamer RenderWare & du scanner Android
    mta_port::game_android::MtaAndroidGameBackend backend;
    const auto scan = backend.scanUserGameDataDir(tmpRoot.string());
    check(scan.readyForRenderWareLoader && scan.hasGtaDat && scan.hasGta3Img,
          "MtaAndroidGameBackend auto-detects extracted files/ subdir & texdb/gta3.img");

    mta_port::rw::RwWorldStreamer streamer;
    check(streamer.mountUserDataDir(tmpRoot.string()),
          "RwWorldStreamer mounts synthetic Mobile GTA:SA dir (case-insensitive paths)");
    const auto st = streamer.stats();
    check(st.isMobileLayout && st.imgArchivesLoaded == 1u && st.totalImgEntries == 5u &&
              st.binaryIplFilesLoaded == 1u && st.totalMapInstances == 2u,
          "RwWorldStreamer indexed IMG v2, IDE, text IPL & binary bnry IPL");

    const auto near = streamer.queryNearbyInstances(2495.0f, -1686.0f, 13.5f, 30.0f, 16u);
    check(near.size() == 2u && near[0]->modelNameLower == "test_mobile_house",
          "RwWorldStreamer spatial query returns nearest Grove Street binary IPL object first");

    auto mobMesh = streamer.loadModelMesh("test_mobile_house");
    check(mobMesh != nullptr && mobMesh->isMobileNative &&
              mobMesh->vertices.size() == 4u && mobMesh->totalTriangleCount() == 2u &&
              mobMesh->subMeshes[0].textureNameLower == "synthetic_wall" &&
              std::fabs(mobMesh->vertices[3].u - 1.0f) < 1e-4f,
          "DffParser decoded Mobile OpenGL ES Native DFF (0x0510 + uint16 0x050E tristrip + /512 UV)");

    auto pcMesh = streamer.loadModelMesh("test_pc_prop");
    check(pcMesh != nullptr && !pcMesh->isMobileNative &&
              pcMesh->vertices.size() == 3u && pcMesh->totalTriangleCount() == 1u,
          "DffParser decoded standard PC Geometry DFF cleanly");

    auto texRed = streamer.loadTextureRgba("real_brick");
    check(texRed != nullptr && texRed->width == 4u && texRed->height == 4u &&
              texRed->rgba[0] == 255u && texRed->rgba[1] == 0u && texRed->rgba[2] == 0u,
          "MobileTexDb decoded raw DXT1 texture to exact RGBA8888 red");

    auto texAffGreen = streamer.loadTextureRgba("synthetic_wall");
    check(texAffGreen != nullptr && texAffGreen->width == 8u && texAffGreen->height == 8u &&
              texAffGreen->rgba[0] == 0u && texAffGreen->rgba[1] == 255u && texAffGreen->rgba[2] == 0u,
          "MobileTexDb resolved 'affiliate=' alias + War Drum block-RLE + DXT1 to exact RGBA8888 green");

    // 5. Raycast de collision sol exact sur la géométrie RenderWare chargée (quad horizontal à Z=13.5)
    std::vector<mta_port::rw::RwMapInstance> nearCopies;
    for (const auto* inst : near) {
        if (inst) nearCopies.push_back(*inst);
    }
    float groundZ = 0.0f;
    const bool hitGround = streamer.queryGroundHeight(nearCopies, 2496.0f, -1685.0f, 14.0f, groundZ);
    check(hitGround && std::fabs(groundZ - 13.5f) < 0.05f,
          "RwWorldStreamer::queryGroundHeight hits RenderWare quad surface at exact Z=13.5");

    // 5b. Raycast Spring Arm caméra : segment coupant le quad à Z=13.5 depuis Z=15.5 vers Z=11.5 -> hitDist == 2.0m
    float camHitDist = 0.0f;
    const bool hitArm = streamer.raycastWorldSegment(
        nearCopies, 2496.0f, -1685.0f, 15.5f, 2496.0f, -1685.0f, 11.5f, camHitDist);
    const bool missArm = streamer.raycastWorldSegment(
        nearCopies, 2496.0f, -1685.0f, 15.5f, 2496.0f, -1685.0f, 14.0f, camHitDist);
    check(hitArm && std::fabs(camHitDist - 2.0f) < 0.05f && !missArm,
          "RwWorldStreamer::raycastWorldSegment detects Spring Arm obstacle at exact 2.0m and clears unobstructed path");

    // 5c. Collision sol en vol (maxStepUp=0.12m) ne téléporte jamais vers un toit/corniche +0.60m au-dessus
    float roofZ = 0.0f;
    const bool airGrabRoof = streamer.queryGroundHeight(nearCopies, 2496.0f, -1685.0f, 12.9f, roofZ, 0.12f, false);
    const bool stepUpCurb = streamer.queryGroundHeight(nearCopies, 2496.0f, -1685.0f, 13.15f, roofZ, 0.48f, false);
    check(!airGrabRoof && stepUpCurb && std::fabs(roofZ - 13.5f) < 0.05f,
          "RwWorldStreamer::queryGroundHeight rejects overhanging roof mid-jump (0.12m) while climbing 0.35m curb");

    // 5d. Capsule 3D anti-traversée de mur + glissement diagonal + arête de pilier (quad pivoté 90° autour de X -> mur Y=-1686, Z in [13.5..15.5])
    {
        mta_port::rw::RwMapInstance wallInst = nearCopies[0];
        wallInst.rotX = -0.70710678f;  // conjugué dans buildInstanceRotation3x3 -> +90° autour de X (local +Y -> world +Z)
        wallInst.rotY = 0.0f;
        wallInst.rotZ = 0.0f;
        wallInst.rotW = 0.70710678f;
        std::vector<mta_port::rw::RwMapInstance> wallList = {wallInst};

        // 1) Sprint direct contre un mur fin : zéro tunneling, arrêt à distance >= radius (0.38m)
        float rx = 0.0f, ry = 0.0f;
        const bool hitDirect = streamer.resolveHorizontalCapsuleMove(
            wallList, 2496.0f, -1686.60f, 13.5f, 2496.0f, -1685.40f, 0.38f, rx, ry);
        check(hitDirect && ry <= -1686.36f,
              "resolveHorizontalCapsuleMove blocks sprint directly into thin vertical wall without tunneling");

        // 2) Glissement fluide diagonal le long de la façade
        float sx = 0.0f, sy = 0.0f;
        const bool hitSlide = streamer.resolveHorizontalCapsuleMove(
            wallList, 2495.50f, -1686.50f, 13.5f, 2496.20f, -1685.90f, 0.38f, sx, sy);
        check(hitSlide && sx > 2496.05f && sy <= -1686.36f,
              "resolveHorizontalCapsuleMove slides smoothly along wall tangent while preserving wall clearance");

        // 3) Arête / coin de pilier à (2495.0, -1686.0) : empêche l'épaule d'entrer dans le pilier
        float cx = 0.0f, cy = 0.0f;
        const bool hitCorner = streamer.resolveHorizontalCapsuleMove(
            wallList, 2494.82f, -1686.55f, 13.5f, 2494.82f, -1686.05f, 0.38f, cx, cy);
        const float cornerDist = std::hypot(cx - 2495.0f, cy - (-1686.0f));
        check(hitCorner && cornerDist >= 0.36f,
              "resolveHorizontalCapsuleMove repels player capsule from sharp pillar edge (no clipping)");

        // 4) Broussaille/buisson non-solide traversable vs arbre (tronc) conservé solide (les 2 maillages en cache!)
        auto bushMesh = streamer.loadModelMesh("sm_agave_1");
        auto palmMesh = streamer.loadModelMesh("veg_palm01");
        check(bushMesh != nullptr && palmMesh != nullptr,
              "Loaded synthetic bush (sm_agave_1) and tree trunk (veg_palm01) into RAM cache");

        mta_port::rw::RwMapInstance bushInst = wallInst;
        bushInst.modelNameLower = "sm_agave_1";
        std::vector<mta_port::rw::RwMapInstance> bushList = {bushInst};
        float bx = 0.0f, by = 0.0f;
        const bool hitBush = streamer.resolveHorizontalCapsuleMove(
            bushList, 2496.0f, -1686.60f, 13.5f, 2496.0f, -1685.40f, 0.38f, bx, by);
        check(!hitBush && std::fabs(by - (-1685.40f)) < 1e-3f,
              "resolveHorizontalCapsuleMove ignores bush/underbrush (sm_agave_1) so player walks freely through brush");

        mta_port::rw::RwMapInstance palmInst = wallInst;
        palmInst.modelNameLower = "veg_palm01";
        std::vector<mta_port::rw::RwMapInstance> palmList = {palmInst};
        float tx = 0.0f, ty = 0.0f;
        const bool hitTree = streamer.resolveHorizontalCapsuleMove(
            palmList, 2496.0f, -1686.60f, 13.5f, 2496.0f, -1685.40f, 0.38f, tx, ty);
        check(hitTree && ty <= -1686.36f,
              "resolveHorizontalCapsuleMove preserves solid collision on tree trunks (veg_palm01 / palm_bark)");
    }

    // 6. Filtrage TOBJ jour/nuit (timeOn=22, timeOff=5 masqué à midi, actif à 23h)
    mta_port::rw::IdeIplWorld tobjWorld;
    tobjWorld.parseIdeText("tobj\n9094, day_lights, txd, 225, 132, 5, 22\n9095, night_lights, txd, 400, 132, 22, 5\nend\n");
    tobjWorld.parseTextIplString("inst\n9094, day_lights, 0, 0, 0, 10, 0, 0, 0, 1, -1\n9095, night_lights, 0, 0, 0, 10, 0, 0, 0, 1, -1\nend\n");
    const auto dayHits = tobjWorld.queryInstancesNear(0, 0, 10, 50.0f, 16u, 0, true, 12);
    const auto nightHits = tobjWorld.queryInstancesNear(0, 0, 10, 50.0f, 16u, 0, true, 23);
    check(dayHits.size() == 1u && dayHits[0]->modelNameLower == "day_lights" &&
              nightHits.size() == 1u && nightHits[0]->modelNameLower == "night_lights",
          "IdeIplWorld TOBJ hour filter cleanly separates day vs night instances");

    // 7. Parseur ANP3 anim/ped.ifp + skinning squelettique RpHAnim/RpSkin
    {
        std::vector<uint8_t> ifp;
        // Header ANP3 (32B) + numAnims=1 (4B)
        ifp.insert(ifp.end(), {'A', 'N', 'P', '3'});
        appendU32(ifp, 128u);
        for (int i = 0; i < 24; ++i) ifp.push_back(0u);
        appendU32(ifp, 1u);
        // Animation header (36B): "WALK_player", numObjs=1, frameSize=32, unk=1
        const std::string aname = "WALK_player";
        for (int i = 0; i < 24; ++i) ifp.push_back(i < static_cast<int>(aname.size()) ? static_cast<uint8_t>(aname[i]) : 0u);
        appendU32(ifp, 1u); appendU32(ifp, 32u); appendU32(ifp, 1u);
        // Object header (36B): "Root", frameType=4 (rot+trans), numFrames=2, boneId=0
        for (int i = 0; i < 24; ++i) ifp.push_back(0u);
        appendU32(ifp, 4u); appendU32(ifp, 2u); appendU32(ifp, 0u);
        // Frame 0: identity quat (0,0,0,4096), t=0, pos=(0,0,0)
        appendU16(ifp, 0u); appendU16(ifp, 0u); appendU16(ifp, 0u); appendU16(ifp, 4096u);
        appendU16(ifp, 0u); appendU16(ifp, 0u); appendU16(ifp, 0u); appendU16(ifp, 0u);
        // Frame 1: identity quat (0,0,0,4096), t=60 (1.0s), pos=(0, 1024=+1.0m fwd, 512=+0.5m Z)
        appendU16(ifp, 0u); appendU16(ifp, 0u); appendU16(ifp, 0u); appendU16(ifp, 4096u);
        appendU16(ifp, 60u); appendU16(ifp, 0u); appendU16(ifp, 1024u); appendU16(ifp, 512u);

        mta_port::rw::IfpArchive arc;
        check(arc.parseBytes(ifp.data(), ifp.size()) && arc.animationCount() == 1u,
              "IfpArchive parsed synthetic ANP3 WALK_player clip");
        const auto* clip = arc.findAnimation("walk_player");
        check(clip != nullptr && std::fabs(clip->durationSec - 1.0f) < 1e-3f,
              "IfpArchive indexed clip duration (1.0s) case-insensitively");

        mta_port::rw::RwMesh pedMesh{};
        pedMesh.vertices.push_back(mta_port::rw::RwVertex{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 255, 255, 255, 255});
        mta_port::rw::RwSkeletonFrame rootFr{};
        rootFr.parent = -1; rootFr.boneId = 0;
        pedMesh.skin.frames.push_back(rootFr);
        pedMesh.skin.boneIdxToFrame.push_back(0);
        pedMesh.skin.invBindMatrices.push_back(rootFr.restLocal);
        pedMesh.skin.vertexBoneIndices.push_back({0, 0, 0, 0});
        pedMesh.skin.vertexBoneWeights.push_back({1.0f, 0.0f, 0.0f, 0.0f});

        std::vector<mta_port::rw::RwVertex> skinned;
        const bool okSkin = mta_port::rw::evaluateSkinnedMesh(pedMesh, clip, 0.5f, true, skinned);
        check(okSkin && skinned.size() == 1u &&
                  std::fabs(skinned[0].py) < 1e-3f && std::fabs(skinned[0].pz - 0.25f) < 1e-3f,
              "evaluateSkinnedMesh interpolated root Z bob (+0.25m) while stripping horizontal root motion");

        std::vector<mta_port::rw::RwVertex> jumpSkinned;
        const bool okJumpSkin = mta_port::rw::evaluateSkinnedMesh(
            pedMesh, clip, 2.5f, true, jumpSkinned, false, true);
        check(okJumpSkin && jumpSkinned.size() == 1u &&
                  std::fabs(jumpSkinned[0].py) < 1e-3f && std::fabs(jumpSkinned[0].pz) < 1e-3f,
              "evaluateSkinnedMesh clamps non-looping jump clip and strips vertical root motion");
    }

    streamer.unmount();
    fs::remove_all(tmpRoot, ec);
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
    testRenderWareParsersAndStreamer();

    std::cout << "=== Résultat mta_port_tests : " << (gTestsRun - gTestsFailed)
              << "/" << gTestsRun << " réussis ===\n";
    return gTestsFailed == 0 ? 0 : 1;
}
