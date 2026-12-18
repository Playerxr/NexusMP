#pragma once

#include "nexus/core/types.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace nexus::core {

/**
 * Bounds-checked network binary serializer/deserializer (Little-Endian wire format).
 * Rejects truncated or oversized strings/payloads to prevent buffer overreads on untrusted UDP packets.
 */
class BitStream {
public:
    static constexpr std::size_t kMaxStringBytes = 65535;

    BitStream() = default;
    explicit BitStream(std::vector<std::uint8_t> buffer) : buffer_(std::move(buffer)) {}
    BitStream(const std::uint8_t* data, std::size_t size) : buffer_(data, data + size) {}

    void clear() noexcept {
        buffer_.clear();
        readOffset_ = 0;
    }

    void writeBool(bool v) { writeU8(v ? 1U : 0U); }

    void writeU8(std::uint8_t v) { buffer_.push_back(v); }

    void writeU16(std::uint16_t v) {
        buffer_.push_back(static_cast<std::uint8_t>(v & 0xFFU));
        buffer_.push_back(static_cast<std::uint8_t>((v >> 8U) & 0xFFU));
    }

    void writeU32(std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            buffer_.push_back(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFU));
        }
    }

    void writeU64(std::uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            buffer_.push_back(static_cast<std::uint8_t>((v >> (i * 8)) & 0xFFU));
        }
    }

    void writeF32(float v) {
        std::uint32_t bits = 0;
        static_assert(sizeof(float) == sizeof(std::uint32_t));
        std::memcpy(&bits, &v, sizeof(float));
        writeU32(bits);
    }

    void writeVec3(const Vec3& v) {
        writeF32(v.x);
        writeF32(v.y);
        writeF32(v.z);
    }

    bool writeString(std::string_view s) {
        if (s.size() > kMaxStringBytes) {
            return false;
        }
        writeU16(static_cast<std::uint16_t>(s.size()));
        buffer_.insert(buffer_.end(), s.begin(), s.end());
        return true;
    }

    bool readBool(bool& out) noexcept {
        std::uint8_t b = 0;
        if (!readU8(b)) return false;
        out = (b != 0);
        return true;
    }

    bool readU8(std::uint8_t& out) noexcept {
        if (readOffset_ + 1 > buffer_.size()) return false;
        out = buffer_[readOffset_++];
        return true;
    }

    bool readU16(std::uint16_t& out) noexcept {
        if (readOffset_ + 2 > buffer_.size()) return false;
        out = static_cast<std::uint16_t>(buffer_[readOffset_]) |
              static_cast<std::uint16_t>(static_cast<std::uint16_t>(buffer_[readOffset_ + 1]) << 8U);
        readOffset_ += 2;
        return true;
    }

    bool readU32(std::uint32_t& out) noexcept {
        if (readOffset_ + 4 > buffer_.size()) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            out |= (static_cast<std::uint32_t>(buffer_[readOffset_ + i]) << (i * 8));
        }
        readOffset_ += 4;
        return true;
    }

    bool readU64(std::uint64_t& out) noexcept {
        if (readOffset_ + 8 > buffer_.size()) return false;
        out = 0;
        for (int i = 0; i < 8; ++i) {
            out |= (static_cast<std::uint64_t>(buffer_[readOffset_ + i]) << (i * 8));
        }
        readOffset_ += 8;
        return true;
    }

    bool readF32(float& out) noexcept {
        std::uint32_t bits = 0;
        if (!readU32(bits)) return false;
        std::memcpy(&out, &bits, sizeof(float));
        return std::isfinite(out);
    }

    bool readVec3(Vec3& out) noexcept {
        return readF32(out.x) && readF32(out.y) && readF32(out.z);
    }

    bool readString(std::string& out) {
        std::uint16_t len = 0;
        if (!readU16(len)) return false;
        if (readOffset_ + len > buffer_.size()) return false;
        out.assign(reinterpret_cast<const char*>(buffer_.data() + readOffset_), len);
        readOffset_ += len;
        return true;
    }

    const std::vector<std::uint8_t>& data() const noexcept { return buffer_; }
    std::size_t size() const noexcept { return buffer_.size(); }
    std::size_t remainingBytes() const noexcept {
        return readOffset_ <= buffer_.size() ? (buffer_.size() - readOffset_) : 0;
    }

private:
    std::vector<std::uint8_t> buffer_{};
    std::size_t readOffset_{0};
};

} // namespace nexus::core
