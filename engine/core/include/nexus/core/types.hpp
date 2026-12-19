#pragma once

#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace nexus::core {

using EntityId = std::uint64_t;
constexpr EntityId kInvalidEntityId = 0;

enum class EntityType : std::uint8_t {
    Unknown  = 0,
    Player   = 1,
    Vehicle  = 2,
    Building = 3,
    Object   = 4,
    Zone     = 5,
    Marker   = 6
};

inline const char* entityTypeToString(EntityType type) noexcept {
    switch (type) {
        case EntityType::Player:   return "player";
        case EntityType::Vehicle:  return "vehicle";
        case EntityType::Building: return "building";
        case EntityType::Object:   return "object";
        case EntityType::Zone:     return "zone";
        case EntityType::Marker:   return "marker";
        default:                   return "unknown";
    }
}

inline EntityType entityTypeFromString(const std::string& str) noexcept {
    if (str == "player")   return EntityType::Player;
    if (str == "vehicle")  return EntityType::Vehicle;
    if (str == "building") return EntityType::Building;
    if (str == "object")   return EntityType::Object;
    if (str == "zone")     return EntityType::Zone;
    if (str == "marker")   return EntityType::Marker;
    return EntityType::Unknown;
}

struct Vec3 {
    float x{0.0f};
    float y{0.0f};
    float z{0.0f};

    constexpr Vec3() = default;
    constexpr Vec3(float px, float py, float pz) : x(px), y(py), z(pz) {}

    constexpr Vec3 operator+(const Vec3& rhs) const noexcept {
        return {x + rhs.x, y + rhs.y, z + rhs.z};
    }

    constexpr Vec3 operator-(const Vec3& rhs) const noexcept {
        return {x - rhs.x, y - rhs.y, z - rhs.z};
    }

    constexpr Vec3 operator*(float scalar) const noexcept {
        return {x * scalar, y * scalar, z * scalar};
    }

    constexpr float dot(const Vec3& rhs) const noexcept {
        return x * rhs.x + y * rhs.y + z * rhs.z;
    }

    constexpr float lengthSquared() const noexcept {
        return x * x + y * y + z * z;
    }

    float length() const noexcept {
        return std::sqrt(lengthSquared());
    }

    float distanceTo(const Vec3& other) const noexcept {
        return (*this - other).length();
    }

    Vec3 normalized() const noexcept {
        const float len = length();
        if (len <= 1e-6f) {
            return {0.0f, 0.0f, 0.0f};
        }
        return {x / len, y / len, z / len};
    }
};

template <typename T>
struct Result {
    bool ok{false};
    T value{};
    std::string error{};

    static Result<T> success(T val) {
        return Result<T>{true, std::move(val), {}};
    }

    static Result<T> failure(std::string err) {
        return Result<T>{false, T{}, std::move(err)};
    }
};

struct Status {
    bool ok{true};
    std::string error{};

    static Status success() { return {true, {}}; }
    static Status failure(std::string err) { return {false, std::move(err)}; }
};

} // namespace nexus::core
