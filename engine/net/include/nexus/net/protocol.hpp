#pragma once

#include "nexus/core/bitstream.hpp"
#include "nexus/core/element_tree.hpp"
#include "nexus/core/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace nexus::net {

constexpr std::uint32_t kProtocolMagic = 0x4E584D50U; // "NXMP"
constexpr std::uint16_t kProtocolVersion = 1;

enum class NetChannel : std::uint8_t {
    UnreliableSequenced = 0,
    ReliableOrdered     = 1
};

enum class PacketType : std::uint8_t {
    ClientHello       = 1,
    ServerWelcome     = 2,
    WorldSnapshot     = 3,
    PlayerPureSync    = 4,
    EntityStateDelta  = 5,
    ActionRequest     = 6,
    ActionResult      = 7,
    Disconnect        = 8,
    ChatMessage       = 9,
    CustomLuaEvent    = 10
};

struct PacketHeader {
    std::uint32_t magic{kProtocolMagic};
    std::uint16_t version{kProtocolVersion};
    PacketType type{PacketType::ClientHello};
    NetChannel channel{NetChannel::ReliableOrdered};
    std::uint32_t sequence{0};

    void write(core::BitStream& bs) const {
        bs.writeU32(magic);
        bs.writeU16(version);
        bs.writeU8(static_cast<std::uint8_t>(type));
        bs.writeU8(static_cast<std::uint8_t>(channel));
        bs.writeU32(sequence);
    }

    bool read(core::BitStream& bs) noexcept {
        std::uint8_t rawType = 0;
        std::uint8_t rawChan = 0;
        if (!bs.readU32(magic) || magic != kProtocolMagic) return false;
        if (!bs.readU16(version) || version != kProtocolVersion) return false;
        if (!bs.readU8(rawType) || !bs.readU8(rawChan) || !bs.readU32(sequence)) return false;
        type = static_cast<PacketType>(rawType);
        channel = static_cast<NetChannel>(rawChan);
        return true;
    }
};

struct ClientHelloPacket {
    std::string playerName{};
    std::string requestedRole{}; // demo role token verified by server policy

    std::vector<std::uint8_t> encode(std::uint32_t seq) const {
        core::BitStream bs;
        PacketHeader{kProtocolMagic, kProtocolVersion, PacketType::ClientHello, NetChannel::ReliableOrdered, seq}.write(bs);
        bs.writeString(playerName);
        bs.writeString(requestedRole);
        return bs.data();
    }

    static bool decodePayload(core::BitStream& bs, ClientHelloPacket& out) {
        return bs.readString(out.playerName) && bs.readString(out.requestedRole);
    }
};

struct ServerWelcomePacket {
    bool accepted{false};
    core::EntityId playerEntityId{core::kInvalidEntityId};
    std::string assignedRole{};
    std::string profileJson{};
    std::string profileSha256{};
    std::string rejectReason{};

    std::vector<std::uint8_t> encode(std::uint32_t seq) const {
        core::BitStream bs;
        PacketHeader{kProtocolMagic, kProtocolVersion, PacketType::ServerWelcome, NetChannel::ReliableOrdered, seq}.write(bs);
        bs.writeBool(accepted);
        bs.writeU64(playerEntityId);
        bs.writeString(assignedRole);
        bs.writeString(profileJson);
        bs.writeString(profileSha256);
        bs.writeString(rejectReason);
        return bs.data();
    }

    static bool decodePayload(core::BitStream& bs, ServerWelcomePacket& out) {
        return bs.readBool(out.accepted) &&
               bs.readU64(out.playerEntityId) &&
               bs.readString(out.assignedRole) &&
               bs.readString(out.profileJson) &&
               bs.readString(out.profileSha256) &&
               bs.readString(out.rejectReason);
    }
};

struct WorldSnapshotPacket {
    std::vector<core::Element> elements{};

    std::vector<std::uint8_t> encode(std::uint32_t seq) const {
        core::BitStream bs;
        PacketHeader{kProtocolMagic, kProtocolVersion, PacketType::WorldSnapshot, NetChannel::ReliableOrdered, seq}.write(bs);
        bs.writeU16(static_cast<std::uint16_t>(elements.size()));
        for (const auto& e : elements) {
            bs.writeU64(e.id);
            bs.writeU8(static_cast<std::uint8_t>(e.type));
            bs.writeU64(e.ownerId);
            bs.writeString(e.tag);
            bs.writeString(e.displayName);
            bs.writeVec3(e.position);
            bs.writeVec3(e.forward);
            bs.writeU16(static_cast<std::uint16_t>(e.states.size()));
            for (const auto& [k, v] : e.states) {
                bs.writeString(k);
                bs.writeString(v);
            }
        }
        return bs.data();
    }

    static bool decodePayload(core::BitStream& bs, WorldSnapshotPacket& out) {
        std::uint16_t count = 0;
        if (!bs.readU16(count)) return false;
        out.elements.clear();
        out.elements.reserve(count);
        for (std::uint16_t i = 0; i < count; ++i) {
            core::Element e{};
            std::uint8_t rawType = 0;
            std::uint16_t stateCount = 0;
            if (!bs.readU64(e.id) ||
                !bs.readU8(rawType) ||
                !bs.readU64(e.ownerId) ||
                !bs.readString(e.tag) ||
                !bs.readString(e.displayName) ||
                !bs.readVec3(e.position) ||
                !bs.readVec3(e.forward) ||
                !bs.readU16(stateCount)) {
                return false;
            }
            e.type = static_cast<core::EntityType>(rawType);
            for (std::uint16_t s = 0; s < stateCount; ++s) {
                std::string k, v;
                if (!bs.readString(k) || !bs.readString(v)) return false;
                e.states[std::move(k)] = std::move(v);
            }
            out.elements.push_back(std::move(e));
        }
        return true;
    }
};

struct PlayerPureSyncPacket {
    core::EntityId entityId{core::kInvalidEntityId};
    core::Vec3 position{};
    core::Vec3 forward{0.0f, 1.0f, 0.0f};
    core::Vec3 velocity{};
    float deltaTimeSec{0.05f};

    std::vector<std::uint8_t> encode(std::uint32_t seq) const {
        core::BitStream bs;
        PacketHeader{kProtocolMagic, kProtocolVersion, PacketType::PlayerPureSync, NetChannel::UnreliableSequenced, seq}.write(bs);
        bs.writeU64(entityId);
        bs.writeVec3(position);
        bs.writeVec3(forward);
        bs.writeVec3(velocity);
        bs.writeF32(deltaTimeSec);
        return bs.data();
    }

    static bool decodePayload(core::BitStream& bs, PlayerPureSyncPacket& out) {
        return bs.readU64(out.entityId) &&
               bs.readVec3(out.position) &&
               bs.readVec3(out.forward) &&
               bs.readVec3(out.velocity) &&
               bs.readF32(out.deltaTimeSec);
    }
};

struct EntityStateDeltaPacket {
    core::EntityId entityId{core::kInvalidEntityId};
    std::string stateKey{};
    std::string stateValue{};

    std::vector<std::uint8_t> encode(std::uint32_t seq) const {
        core::BitStream bs;
        PacketHeader{kProtocolMagic, kProtocolVersion, PacketType::EntityStateDelta, NetChannel::ReliableOrdered, seq}.write(bs);
        bs.writeU64(entityId);
        bs.writeString(stateKey);
        bs.writeString(stateValue);
        return bs.data();
    }

    static bool decodePayload(core::BitStream& bs, EntityStateDeltaPacket& out) {
        return bs.readU64(out.entityId) &&
               bs.readString(out.stateKey) &&
               bs.readString(out.stateValue);
    }
};

struct ActionRequestPacket {
    std::uint32_t requestId{0};
    std::string actionId{};
    core::EntityId targetEntityId{core::kInvalidEntityId};

    std::vector<std::uint8_t> encode(std::uint32_t seq) const {
        core::BitStream bs;
        PacketHeader{kProtocolMagic, kProtocolVersion, PacketType::ActionRequest, NetChannel::ReliableOrdered, seq}.write(bs);
        bs.writeU32(requestId);
        bs.writeString(actionId);
        bs.writeU64(targetEntityId);
        return bs.data();
    }

    static bool decodePayload(core::BitStream& bs, ActionRequestPacket& out) {
        return bs.readU32(out.requestId) &&
               bs.readString(out.actionId) &&
               bs.readU64(out.targetEntityId);
    }
};

struct ActionResultPacket {
    std::uint32_t requestId{0};
    bool success{false};
    std::string actionId{};
    std::string message{};
    std::string visualFeedback{};

    std::vector<std::uint8_t> encode(std::uint32_t seq) const {
        core::BitStream bs;
        PacketHeader{kProtocolMagic, kProtocolVersion, PacketType::ActionResult, NetChannel::ReliableOrdered, seq}.write(bs);
        bs.writeU32(requestId);
        bs.writeBool(success);
        bs.writeString(actionId);
        bs.writeString(message);
        bs.writeString(visualFeedback);
        return bs.data();
    }

    static bool decodePayload(core::BitStream& bs, ActionResultPacket& out) {
        return bs.readU32(out.requestId) &&
               bs.readBool(out.success) &&
               bs.readString(out.actionId) &&
               bs.readString(out.message) &&
               bs.readString(out.visualFeedback);
    }
};

struct ChatMessagePacket {
    std::string text{};
    std::uint8_t r{240};
    std::uint8_t g{244};
    std::uint8_t b{248};

    std::vector<std::uint8_t> encode(std::uint32_t seq) const {
        core::BitStream bs;
        PacketHeader{kProtocolMagic, kProtocolVersion, PacketType::ChatMessage, NetChannel::ReliableOrdered, seq}.write(bs);
        bs.writeString(text);
        bs.writeU8(r);
        bs.writeU8(g);
        bs.writeU8(b);
        return bs.data();
    }

    static bool decodePayload(core::BitStream& bs, ChatMessagePacket& out) {
        return bs.readString(out.text) && bs.readU8(out.r) && bs.readU8(out.g) && bs.readU8(out.b);
    }
};

struct CustomLuaEventPacket {
    std::string eventName{};
    core::EntityId sourceEntity{core::kInvalidEntityId};
    core::EntityId targetEntity{core::kInvalidEntityId};
    std::string arg{};

    std::vector<std::uint8_t> encode(std::uint32_t seq) const {
        core::BitStream bs;
        PacketHeader{kProtocolMagic, kProtocolVersion, PacketType::CustomLuaEvent, NetChannel::ReliableOrdered, seq}.write(bs);
        bs.writeString(eventName);
        bs.writeU64(sourceEntity);
        bs.writeU64(targetEntity);
        bs.writeString(arg);
        return bs.data();
    }

    static bool decodePayload(core::BitStream& bs, CustomLuaEventPacket& out) {
        return bs.readString(out.eventName) &&
               bs.readU64(out.sourceEntity) &&
               bs.readU64(out.targetEntity) &&
               bs.readString(out.arg);
    }
};

} // namespace nexus::net
