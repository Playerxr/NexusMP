#include "nexus/net/game_client.hpp"
#include "nexus/core/logger.hpp"
#include "nexus/core/sha256.hpp"

namespace nexus::client {

GameClient::GameClient()
    : clientResources_(false, world_, permissions_, eventBus_) {
    radialMenu_.setNetworkDispatcher([this](const ui::RadialDispatchRequest& req) {
        sendActionRequest(req.actionId, req.targetId);
    });
    clientResources_.setChatOutputSink(
        [this](core::EntityId /*target*/, const std::string& text, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
            if (chatLog_.size() >= 40) chatLog_.pop_front();
            chatLog_.push_back(ChatLine{text, r, g, b});
        });
    clientResources_.setRemoteEventSink(
        [this](const std::string& evName, core::EntityId /*src*/, core::EntityId /*dst*/, const std::string& arg) {
            triggerServerEvent(evName, arg);
        });
}

core::Status GameClient::connectToServer(
    const std::string& host,
    std::uint16_t port,
    const std::string& playerName,
    const std::string& requestedRole) {
    disconnect();

    auto bindSt = transport_.bindAny(0);
    if (!bindSt.ok) {
        return bindSt;
    }

    serverEndpoint_.host = host;
    serverEndpoint_.port = port;

    net::ClientHelloPacket hello{};
    hello.playerName = playerName;
    hello.requestedRole = requestedRole;

    if (!transport_.sendTo(serverEndpoint_, hello.encode(txSequence_++))) {
        transport_.close();
        return core::Status::failure("Failed to send ClientHello packet");
    }
    return core::Status::success();
}

void GameClient::disconnect() {
    if (connected_ && transport_.isOpen()) {
        core::BitStream bs;
        net::PacketHeader{
            net::kProtocolMagic,
            net::kProtocolVersion,
            net::PacketType::Disconnect,
            net::NetChannel::ReliableOrdered,
            txSequence_++}
            .write(bs);
        transport_.sendTo(serverEndpoint_, bs.data());
    }
    transport_.close();
    connected_ = false;
    localPlayerId_ = core::kInvalidEntityId;
    assignedRole_.clear();
    clientResources_.stopAll();
    radialMenu_.clear();
    world_.clear();
    permissions_.clear();
    interactions_.clear();
    eventBus_.clear();
    chatLog_.clear();
    lastActionResult_.reset();
}

void GameClient::tick() {
    net::UdpDatagram dgram;
    int count = 0;
    while (count < 256 && transport_.pollReceive(dgram)) {
        handleDatagram(dgram);
        ++count;
    }
}

void GameClient::handleDatagram(const net::UdpDatagram& dgram) {
    if (!(dgram.sender == serverEndpoint_)) {
        return; // Ignore packets from unknown hosts
    }
    core::BitStream bs(dgram.payload);
    net::PacketHeader hdr{};
    if (!hdr.read(bs)) return;

    switch (hdr.type) {
        case net::PacketType::ServerWelcome:
            handleServerWelcome(bs);
            break;
        case net::PacketType::WorldSnapshot:
            handleWorldSnapshot(bs);
            break;
        case net::PacketType::PlayerPureSync:
            handlePlayerPureSync(bs);
            break;
        case net::PacketType::EntityStateDelta:
            handleEntityStateDelta(bs);
            break;
        case net::PacketType::ActionResult:
            handleActionResult(bs);
            break;
        case net::PacketType::ChatMessage:
            handleChatMessage(bs);
            break;
        case net::PacketType::CustomLuaEvent:
            handleCustomLuaEvent(bs);
            break;
        default:
            break;
    }
}

void GameClient::handleServerWelcome(core::BitStream& bs) {
    net::ServerWelcomePacket welcome{};
    if (!net::ServerWelcomePacket::decodePayload(bs, welcome)) return;
    if (!welcome.accepted) {
        core::Logger::warn("Client", "Connection rejected: " + welcome.rejectReason);
        disconnect();
        return;
    }

    // Verify integrity of received ServerProfile
    const std::string computedHash = core::Sha256::hashHex(welcome.profileJson);
    if (computedHash != welcome.profileSha256) {
        core::Logger::security("Client", "Profile SHA-256 integrity check failed!");
        disconnect();
        return;
    }

    auto profRes = config::ServerProfile::fromJsonString(welcome.profileJson);
    if (!profRes.ok) {
        core::Logger::security("Client", "Rejected invalid ServerProfile: " + profRes.error);
        disconnect();
        return;
    }

    activeProfile_ = std::move(profRes.value);
    localPlayerId_ = welcome.playerEntityId;
    assignedRole_ = welcome.assignedRole;

    // Dynamically transform client engine behavior, RBAC, UI theme, HUD & Radial Menus
    activeProfile_.applyToCore(permissions_, interactions_);
    permissions_.assignEntityRole(localPlayerId_, assignedRole_);
    radialMenu_.loadFromProfile(activeProfile_);
    uiState_.applyServerProfile(activeProfile_);

    clientResources_.setRootDirectory(resourcesDir_);
    clientResources_.startForProfile(activeProfile_, false);

    connected_ = true;
    uiState_.pushNotification(
        activeProfile_.identity.name,
        "Profil serveur chargé (" + activeProfile_.theme.primaryColor + ")",
        "success");
}

void GameClient::handleWorldSnapshot(core::BitStream& bs) {
    net::WorldSnapshotPacket snap{};
    if (!net::WorldSnapshotPacket::decodePayload(bs, snap)) return;

    world_.clear();
    for (auto& elem : snap.elements) {
        const core::EntityId id = elem.id;
        const std::string role = elem.getState("role", "");
        world_.upsertElement(std::move(elem));
        if (!role.empty()) {
            permissions_.setEntityRoles(id, {role});
        }
    }
    if (localPlayerId_ != core::kInvalidEntityId && !assignedRole_.empty()) {
        permissions_.setEntityRoles(localPlayerId_, {assignedRole_});
    }
}

void GameClient::handlePlayerPureSync(core::BitStream& bs) {
    net::PlayerPureSyncPacket sync{};
    if (!net::PlayerPureSyncPacket::decodePayload(bs, sync)) return;
    world_.setPosition(sync.entityId, sync.position, sync.velocity);
    world_.setForward(sync.entityId, sync.forward);
}

void GameClient::handleEntityStateDelta(core::BitStream& bs) {
    net::EntityStateDeltaPacket delta{};
    if (!net::EntityStateDeltaPacket::decodePayload(bs, delta)) return;
    world_.setState(delta.entityId, delta.stateKey, delta.stateValue);
}

void GameClient::handleActionResult(core::BitStream& bs) {
    net::ActionResultPacket res{};
    if (!net::ActionResultPacket::decodePayload(bs, res)) return;
    uiState_.pushNotification(
        res.success ? "Interaction" : "Action refusée",
        res.message,
        res.visualFeedback);
    lastActionResult_ = std::move(res);
}

void GameClient::handleChatMessage(core::BitStream& bs) {
    net::ChatMessagePacket pkt{};
    if (!net::ChatMessagePacket::decodePayload(bs, pkt)) return;
    if (chatLog_.size() >= 40) chatLog_.pop_front();
    chatLog_.push_back(ChatLine{std::move(pkt.text), pkt.r, pkt.g, pkt.b});
}

void GameClient::handleCustomLuaEvent(core::BitStream& bs) {
    net::CustomLuaEventPacket pkt{};
    if (!net::CustomLuaEventPacket::decodePayload(bs, pkt)) return;
    core::EventPayload ev{};
    ev.name = pkt.eventName;
    ev.sourceEntity = pkt.sourceEntity;
    ev.targetEntity = pkt.targetEntity;
    ev.fromRemote = true;
    ev.args["detail"] = pkt.arg;
    eventBus_.emit(ev);
}

void GameClient::sendLocalMovement(const core::Vec3& newPos, const core::Vec3& forward, float dtSec) {
    if (!connected_ || localPlayerId_ == core::kInvalidEntityId) return;

    // Client-side prediction update
    world_.setPosition(localPlayerId_, newPos);
    world_.setForward(localPlayerId_, forward);

    net::PlayerPureSyncPacket pkt{};
    pkt.entityId = localPlayerId_;
    pkt.position = newPos;
    pkt.forward = forward;
    pkt.deltaTimeSec = dtSec;
    transport_.sendTo(serverEndpoint_, pkt.encode(txSequence_++));
}

std::vector<core::ContextualCandidate> GameClient::scanNearbyInteractions() const {
    if (!connected_ || !activeProfile_.features.contextualInteractions) {
        return {};
    }
    return interactions_.detectContext(localPlayerId_, world_, permissions_);
}

std::uint32_t GameClient::sendActionRequest(const std::string& actionId, core::EntityId targetEntityId) {
    if (!connected_) return 0;
    net::ActionRequestPacket req{};
    req.requestId = nextRequestId_++;
    req.actionId = actionId;
    req.targetEntityId = targetEntityId;
    transport_.sendTo(serverEndpoint_, req.encode(txSequence_++));
    return req.requestId;
}

void GameClient::sendChatOrCommand(const std::string& text) {
    if (!connected_ || text.empty()) return;
    net::ChatMessagePacket pkt{};
    pkt.text = text;
    transport_.sendTo(serverEndpoint_, pkt.encode(txSequence_++));
}

void GameClient::triggerServerEvent(const std::string& eventName, const std::string& arg) {
    if (!connected_ || eventName.empty()) return;
    net::CustomLuaEventPacket pkt{};
    pkt.eventName = eventName;
    pkt.sourceEntity = localPlayerId_;
    pkt.targetEntity = world_.rootId();
    pkt.arg = arg;
    transport_.sendTo(serverEndpoint_, pkt.encode(txSequence_++));
}

std::optional<net::ActionResultPacket> GameClient::popLastActionResult() {
    auto out = std::move(lastActionResult_);
    lastActionResult_.reset();
    return out;
}

} // namespace nexus::client
