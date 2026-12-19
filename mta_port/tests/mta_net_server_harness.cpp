/*****************************************************************************
 *  mta_port — Harnais de test serveur CNetServer (TU séparé pour éviter toute
 *  collision de types globaux entre Client/sdk/net/CNet.h et Server/sdk/net/CNetServer.h)
 *****************************************************************************/
#include "mta_port/open_server_net.hpp"

#include <net/Packets.h>

#include <cstring>
#include <memory>

namespace mta_port::tests {

struct ServerEchoState {
    mta_port::net::OpenMtaServerNet* server{nullptr};
    int packetsReceived{0};
    unsigned char lastPacketId{0};
    unsigned int lastElementId{0};
    float lastX{0.0f};
    float lastY{0.0f};
    float lastZ{0.0f};
};

static ServerEchoState gServerEchoState{};

static bool OnServerPacket(
    unsigned char ucPacketID,
    const NetServerPlayerID& socket,
    NetBitStreamInterface* bitStream,
    SNetExtraInfo* /*extraInfo*/) {
    gServerEchoState.packetsReceived += 1;
    gServerEchoState.lastPacketId = ucPacketID;
    if (bitStream) {
        ElementID elemId;
        float x = 0.0f, y = 0.0f, z = 0.0f;
        if (bitStream->Read(elemId) && bitStream->Read(x) && bitStream->Read(y) && bitStream->Read(z)) {
            gServerEchoState.lastElementId = elemId.Value();
            gServerEchoState.lastX = x;
            gServerEchoState.lastY = y;
            gServerEchoState.lastZ = z;

            // Echo PACKET_ID_RETURN_SYNC back to client via real CNetServer::SendPacket
            if (gServerEchoState.server) {
                NetBitStreamInterface* reply =
                    gServerEchoState.server->AllocateNetServerBitStream(bitStream->Version());
                if (reply) {
                    reply->Write(elemId);
                    reply->Write(x);
                    reply->Write(y);
                    reply->Write(z);
                    gServerEchoState.server->SendPacket(
                        static_cast<unsigned char>(PACKET_ID_RETURN_SYNC),
                        socket,
                        reply,
                        false,
                        PACKET_PRIORITY_HIGH,
                        PACKET_RELIABILITY_RELIABLE_ORDERED);
                    gServerEchoState.server->DeallocateNetServerBitStream(reply);
                }
            }
        }
    }
    return true;
}

class OpenServerHarness {
public:
    OpenServerHarness() = default;
    ~OpenServerHarness() { stop(); }

    unsigned short startLoopback() {
        gServerEchoState = {};
        m_server = std::make_unique<mta_port::net::OpenMtaServerNet>();
        gServerEchoState.server = m_server.get();
        m_server->RegisterPacketHandler(&OnServerPacket);
        if (!m_server->StartNetwork("127.0.0.1", 0, 32, "MTA-OpenNet-Loopback")) {
            return 0;
        }
        return m_server->GetBoundPort();
    }

    void pulse() {
        if (m_server) m_server->DoPulse();
    }

    void stop() {
        if (m_server) {
            m_server->StopNetwork();
            m_server.reset();
        }
        gServerEchoState.server = nullptr;
    }

    int receivedCount() const { return gServerEchoState.packetsReceived; }
    unsigned char lastPacketId() const { return gServerEchoState.lastPacketId; }
    unsigned int lastElementId() const { return gServerEchoState.lastElementId; }
    float lastX() const { return gServerEchoState.lastX; }
    float lastY() const { return gServerEchoState.lastY; }
    float lastZ() const { return gServerEchoState.lastZ; }

private:
    std::unique_ptr<mta_port::net::OpenMtaServerNet> m_server;
};

static std::unique_ptr<OpenServerHarness> gHarness;

unsigned short StartLoopbackMtaServer() {
    gHarness = std::make_unique<OpenServerHarness>();
    return gHarness->startLoopback();
}

void PulseLoopbackMtaServer() {
    if (gHarness) gHarness->pulse();
}

bool VerifyLoopbackMtaServerReceived(unsigned char expectedPktId, unsigned int expectedElemId) {
    if (!gHarness) return false;
    return gHarness->receivedCount() >= 1 &&
           gHarness->lastPacketId() == expectedPktId &&
           gHarness->lastElementId() == expectedElemId;
}

void StopLoopbackMtaServer() {
    gHarness.reset();
}

}  // namespace mta_port::tests
