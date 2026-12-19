#include "nexus/server/dedicated_server.hpp"
#include "nexus/config/acl_loader.hpp"
#include "nexus/core/logger.hpp"
#include "nexus/core/sha256.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>

namespace nexus::server {

DedicatedServer::DedicatedServer()
    : resourceManager_(true, world_, permissions_, eventBus_) {
    resourceManager_.setChatOutputSink(
        [this](core::EntityId targetOrRoot, const std::string& text, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
            sendChatTo(targetOrRoot, text, r, g, b);
        });
    resourceManager_.setRemoteEventSink(
        [this](const std::string& evName, core::EntityId src, core::EntityId targetOrRoot, const std::string& arg) {
            sendClientEventTo(evName, src, targetOrRoot, arg);
        });
}

core::Status DedicatedServer::boot(
    const std::string& profilePath,
    const std::string& resourcesDir,
    std::uint16_t udpPort) {
    shutdown();

    auto profRes = config::ServerProfile::fromFile(profilePath);
    if (!profRes.ok) {
        return core::Status::failure("Server boot failed loading profile: " + profRes.error);
    }

    profile_ = std::move(profRes.value);
    profileSha256_ = core::Sha256::hashHex(profile_.rawJson);
    profile_.applyToCore(permissions_, interactions_);

    // Optionally load MTA-style acl.xml if present beside resources directory (merges ACL groups/rights)
    std::string aclCandidate = "acl.xml";
    const auto slashPos = resourcesDir.find_last_of("/\\");
    if (slashPos != std::string::npos) {
        aclCandidate = resourcesDir.substr(0, slashPos) + "/acl.xml";
    }
    std::ifstream aclCheck(aclCandidate);
    if (aclCheck.good()) {
        aclCheck.close();
        auto aclSt = config::AclLoader::mergeFromXmlFile(aclCandidate, permissions_);
        if (!aclSt.ok) {
            core::Logger::warn("Server", "Optional acl.xml ignored: " + aclSt.error);
        } else {
            core::Logger::info("Server", "Loaded MTA ACL rules from " + aclCandidate);
        }
    }

    resourceManager_.setRootDirectory(resourcesDir);
    auto resStatus = resourceManager_.startForProfile(profile_, false);
    if (!resStatus.ok) {
        return core::Status::failure("Server boot failed starting resources: " + resStatus.error);
    }

    auto bindStatus = transport_.bindAny(udpPort);
    if (!bindStatus.ok) {
        return bindStatus;
    }

    core::Logger::info(
        "Server",
        "Booted [" + profile_.identity.name + "] (" + profile_.identity.serverId +
            ") on UDP port " + std::to_string(transport_.localPort()));
    return core::Status::success();
}

void DedicatedServer::shutdown() {
    transport_.close();
    sessions_.clear();
    resourceManager_.stopAll();
    world_.clear();
    permissions_.clear();
    interactions_.clear();
    eventBus_.clear();
}

core::EntityId DedicatedServer::spawnWorldEntity(
    core::EntityType type,
    const std::string& tag,
    const std::string& displayName,
    const core::Vec3& position,
    core::EntityId ownerId) {
    const core::EntityId id = world_.createElement(type, tag, displayName, position);
    if (ownerId != core::kInvalidEntityId) {
        world_.setOwner(id, ownerId);
    }
    return id;
}

void DedicatedServer::tick() {
    net::UdpDatagram dgram;
    int processed = 0;
    while (processed < 256 && transport_.pollReceive(dgram)) {
        handleDatagram(dgram);
        ++processed;
    }
}

void DedicatedServer::handleDatagram(const net::UdpDatagram& dgram) {
    core::BitStream bs(dgram.payload);
    net::PacketHeader hdr{};
    if (!hdr.read(bs)) {
        core::Logger::security("Server", "Dropped malformed packet from " + dgram.sender.toKey());
        return;
    }

    switch (hdr.type) {
        case net::PacketType::ClientHello:
            handleClientHello(dgram.sender, bs);
            break;
        case net::PacketType::PlayerPureSync:
            handlePlayerPureSync(dgram.sender, hdr.sequence, bs);
            break;
        case net::PacketType::ActionRequest:
            handleActionRequest(dgram.sender, bs);
            break;
        case net::PacketType::ChatMessage:
            handleChatMessage(dgram.sender, bs);
            break;
        case net::PacketType::CustomLuaEvent:
            handleCustomLuaEvent(dgram.sender, bs);
            break;
        case net::PacketType::Disconnect:
            handleDisconnect(dgram.sender);
            break;
        default:
            break;
    }
}

void DedicatedServer::handleClientHello(const net::UdpEndpoint& sender, core::BitStream& bs) {
    net::ClientHelloPacket hello{};
    if (!net::ClientHelloPacket::decodePayload(bs, hello) || hello.playerName.empty()) {
        return;
    }

    const std::string key = sender.toKey();
    auto existingIt = sessions_.find(key);
    if (existingIt != sessions_.end()) {
        world_.destroyElement(existingIt->second.playerEntityId);
        sessions_.erase(existingIt);
    }

    // Assign default role unless requested role exists in profile (demo auth ticket flow)
    std::string roleToAssign = profile_.defaultRole;
    if (!hello.requestedRole.empty()) {
        for (const auto& r : profile_.roles) {
            if (r.name == hello.requestedRole) {
                roleToAssign = r.name;
                break;
            }
        }
    }

    const core::EntityId playerId = world_.createElement(
        core::EntityType::Player, "player", hello.playerName, core::Vec3{0.0f, 0.0f, 0.0f});
    world_.setState(playerId, "role", roleToAssign);
    world_.setState(playerId, "cash", std::to_string(profile_.gameplay.startingCash));
    world_.setState(playerId, "cuffed", "false");
    permissions_.assignEntityRole(playerId, roleToAssign);

    ClientSession session{};
    session.endpoint = sender;
    session.playerEntityId = playerId;
    session.playerName = hello.playerName;
    session.assignedRole = roleToAssign;

    net::ServerWelcomePacket welcome{};
    welcome.accepted = true;
    welcome.playerEntityId = playerId;
    welcome.assignedRole = roleToAssign;
    welcome.profileJson = profile_.rawJson;
    welcome.profileSha256 = profileSha256_;

    transport_.sendTo(sender, welcome.encode(session.txSequence++));
    sessions_[key] = std::move(session);

    broadcastWorldSnapshot();

    core::EventPayload joinEv{};
    joinEv.name = "onPlayerJoin";
    joinEv.sourceEntity = playerId;
    joinEv.args["detail"] = hello.playerName;
    eventBus_.emit(joinEv);
}

void DedicatedServer::handlePlayerPureSync(
    const net::UdpEndpoint& sender,
    std::uint32_t seq,
    core::BitStream& bs) {
    const auto it = sessions_.find(sender.toKey());
    if (it == sessions_.end()) return;
    ClientSession& sess = it->second;

    if (seq <= sess.lastMoveSequence && sess.lastMoveSequence != 0) {
        return; // Ignore out-of-order unreliable sync packet
    }

    net::PlayerPureSyncPacket sync{};
    if (!net::PlayerPureSyncPacket::decodePayload(bs, sync)) return;

    // Anti-spoof: client can only move its own authoritative entity
    if (sync.entityId != sess.playerEntityId) {
        core::Logger::security("Server", "Blocked entity spoof in PureSync from " + sess.playerName);
        ++antiCheatRejections_;
        return;
    }

    auto* playerElem = world_.find(sess.playerEntityId);
    if (!playerElem) return;

    // Anti-speedhack / anti-teleport check against ServerProfile max sprint speed
    const float dt = std::clamp(sync.deltaTimeSec, 0.01f, 0.50f);
    const float maxAllowedStep = profile_.gameplay.maxSprintSpeedMps * dt * 1.35f + 0.35f; // +network jitter margin
    const float stepDist = playerElem->position.distanceTo(sync.position);

    core::Vec3 acceptedPos = sync.position;
    if (stepDist > maxAllowedStep) {
        core::Logger::security(
            "Server",
            "Clamped excessive speed/teleport step (" + std::to_string(stepDist) +
                "m > " + std::to_string(maxAllowedStep) + "m) for " + sess.playerName);
        const core::Vec3 dir = (sync.position - playerElem->position).normalized();
        acceptedPos = playerElem->position + dir * maxAllowedStep;
        ++antiCheatRejections_;
    }

    sess.lastMoveSequence = seq;
    world_.setPosition(sess.playerEntityId, acceptedPos, sync.velocity);
    world_.setForward(sess.playerEntityId, sync.forward);

    // Relay authoritative movement to all peers (including reconciled position if clamped)
    net::PlayerPureSyncPacket authoritativeSync = sync;
    authoritativeSync.position = acceptedPos;
    broadcastBytes(authoritativeSync.encode(seq), "");
}

void DedicatedServer::handleActionRequest(const net::UdpEndpoint& sender, core::BitStream& bs) {
    const auto it = sessions_.find(sender.toKey());
    if (it == sessions_.end()) return;
    ClientSession& sess = it->second;

    net::ActionRequestPacket req{};
    if (!net::ActionRequestPacket::decodePayload(bs, req)) return;

    net::ActionResultPacket resPkt{};
    resPkt.requestId = req.requestId;
    resPkt.actionId = req.actionId;

    // 1. Authoritative RBAC + 3D spatial distance + ownership + state check (0.5m lag compensation tolerance)
    const auto valid = interactions_.validateAction(
        sess.playerEntityId, req.targetEntityId, req.actionId, world_, permissions_, 0.5f);
    if (!valid.ok) {
        resPkt.success = false;
        resPkt.message = valid.error;
        resPkt.visualFeedback = "feedback_denied_shake";
        transport_.sendTo(sender, resPkt.encode(sess.txSequence++));
        return;
    }

    const auto* binding = interactions_.findAction(req.actionId);
    resPkt.visualFeedback = binding->visualFeedback;

    // 2. Dispatch into modular Lua 5.4 server resource
    if (!binding->serverFunction.empty()) {
        auto scriptRes = resourceManager_.dispatchServerFunction(
            binding->serverFunction, sess.playerEntityId, req.targetEntityId);
        if (!scriptRes.ok) {
            resPkt.success = false;
            resPkt.message = "Server resource error: " + scriptRes.error;
            resPkt.visualFeedback = "feedback_error";
            transport_.sendTo(sender, resPkt.encode(sess.txSequence++));
            return;
        }
        resPkt.success = scriptRes.value.allowed;
        resPkt.message = scriptRes.value.message;
        if (!scriptRes.value.visualFeedback.empty()) {
            resPkt.visualFeedback = scriptRes.value.visualFeedback;
        }
    } else {
        resPkt.success = true;
        resPkt.message = "Action executed";
    }

    transport_.sendTo(sender, resPkt.encode(sess.txSequence++));

    if (resPkt.success) {
        // Broadcast updated authoritative world state
        broadcastWorldSnapshot();
    }
}

void DedicatedServer::handleChatMessage(const net::UdpEndpoint& sender, core::BitStream& bs) {
    const auto it = sessions_.find(sender.toKey());
    if (it == sessions_.end()) return;
    const ClientSession& sess = it->second;

    net::ChatMessagePacket pkt{};
    if (!net::ChatMessagePacket::decodePayload(bs, pkt) || pkt.text.empty()) return;

    if (pkt.text.front() == '/') {
        // MTA-style slash command execution (/veh, /tp, /help, /money, /pos, ...)
        resourceManager_.executeCommand(sess.playerEntityId, pkt.text);
        broadcastWorldSnapshot();
    } else {
        // Broadcast player chat line to everyone
        sendChatTo(world_.rootId(), sess.playerName + ": " + pkt.text, 245, 248, 252);
    }
}

void DedicatedServer::handleCustomLuaEvent(const net::UdpEndpoint& sender, core::BitStream& bs) {
    const auto it = sessions_.find(sender.toKey());
    if (it == sessions_.end()) return;
    const ClientSession& sess = it->second;

    net::CustomLuaEventPacket pkt{};
    if (!net::CustomLuaEventPacket::decodePayload(bs, pkt)) return;

    core::EventPayload ev{};
    ev.name = pkt.eventName;
    ev.sourceEntity = sess.playerEntityId; // authoritative player identity (never trust spoofed source!)
    ev.targetEntity = pkt.targetEntity;
    ev.fromRemote = true;
    ev.args["detail"] = pkt.arg;

    if (eventBus_.emit(ev)) {
        broadcastWorldSnapshot();
    }
}

void DedicatedServer::sendChatTo(
    core::EntityId targetOrRoot,
    const std::string& text,
    std::uint8_t r,
    std::uint8_t g,
    std::uint8_t b) {
    net::ChatMessagePacket pkt{text, r, g, b};
    for (auto& [key, sess] : sessions_) {
        if (targetOrRoot == world_.rootId() || targetOrRoot == core::kInvalidEntityId ||
            sess.playerEntityId == targetOrRoot) {
            transport_.sendTo(sess.endpoint, pkt.encode(sess.txSequence++));
        }
    }
}

void DedicatedServer::sendClientEventTo(
    const std::string& eventName,
    core::EntityId src,
    core::EntityId targetOrRoot,
    const std::string& arg) {
    net::CustomLuaEventPacket pkt{eventName, src, targetOrRoot, arg};
    for (auto& [key, sess] : sessions_) {
        if (targetOrRoot == world_.rootId() || targetOrRoot == core::kInvalidEntityId ||
            sess.playerEntityId == targetOrRoot) {
            transport_.sendTo(sess.endpoint, pkt.encode(sess.txSequence++));
        }
    }
}

void DedicatedServer::handleDisconnect(const net::UdpEndpoint& sender) {
    const auto it = sessions_.find(sender.toKey());
    if (it == sessions_.end()) return;
    world_.destroyElement(it->second.playerEntityId);
    sessions_.erase(it);
    broadcastWorldSnapshot();
}

void DedicatedServer::broadcastWorldSnapshot() {
    net::WorldSnapshotPacket snap{};
    snap.elements = world_.snapshotAll();
    for (auto& [key, sess] : sessions_) {
        transport_.sendTo(sess.endpoint, snap.encode(sess.txSequence++));
    }
}

void DedicatedServer::broadcastBytes(
    const std::vector<std::uint8_t>& packet,
    const std::string& excludeEndpointKey) {
    for (auto& [key, sess] : sessions_) {
        if (!excludeEndpointKey.empty() && key == excludeEndpointKey) continue;
        transport_.sendTo(sess.endpoint, packet);
    }
}

} // namespace nexus::server
