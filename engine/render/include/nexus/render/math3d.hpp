#pragma once

#include "nexus/core/types.hpp"

#include <array>
#include <cmath>

namespace nexus::render {

struct Mat4 {
    // Column-major 4x4 matrix matching OpenGL ES / Vulkan convention
    std::array<float, 16> m{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f
    };

    const float* data() const noexcept { return m.data(); }

    static Mat4 identity() noexcept { return Mat4{}; }

    static Mat4 multiply(const Mat4& a, const Mat4& b) noexcept {
        Mat4 out{};
        for (int col = 0; col < 4; ++col) {
            for (int row = 0; row < 4; ++row) {
                float sum = 0.0f;
                for (int k = 0; k < 4; ++k) {
                    sum += a.m[k * 4 + row] * b.m[col * 4 + k];
                }
                out.m[col * 4 + row] = sum;
            }
        }
        return out;
    }

    static Mat4 translate(const core::Vec3& t) noexcept {
        Mat4 r = identity();
        r.m[12] = t.x;
        r.m[13] = t.y;
        r.m[14] = t.z;
        return r;
    }

    static Mat4 scale(const core::Vec3& s) noexcept {
        Mat4 r = identity();
        r.m[0] = s.x;
        r.m[5] = s.y;
        r.m[10] = s.z;
        return r;
    }

    // Rotation around vertical world axis (Z-up in NexusMP physics -> converted or Y-up in OpenGL)
    static Mat4 rotateY(float radians) noexcept {
        Mat4 r = identity();
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        r.m[0] = c;
        r.m[2] = -s;
        r.m[8] = s;
        r.m[10] = c;
        return r;
    }

    static Mat4 perspective(float fovYRad, float aspect, float nearZ, float farZ) noexcept {
        Mat4 r{};
        r.m.fill(0.0f);
        const float f = 1.0f / std::tan(fovYRad * 0.5f);
        r.m[0] = f / (aspect > 1e-4f ? aspect : 1.0f);
        r.m[5] = f;
        r.m[10] = (farZ + nearZ) / (nearZ - farZ);
        r.m[11] = -1.0f;
        r.m[14] = (2.0f * farZ * nearZ) / (nearZ - farZ);
        return r;
    }

    static core::Vec3 cross(const core::Vec3& a, const core::Vec3& b) noexcept {
        return {
            a.y * b.z - a.z * b.y,
            a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x
        };
    }

    static Mat4 lookAt(const core::Vec3& eye, const core::Vec3& target, const core::Vec3& up) noexcept {
        const core::Vec3 f = (target - eye).normalized();
        const core::Vec3 s = cross(f, up).normalized();
        const core::Vec3 u = cross(s, f);

        Mat4 r = identity();
        r.m[0] = s.x;  r.m[4] = s.y;  r.m[8]  = s.z;  r.m[12] = -s.dot(eye);
        r.m[1] = u.x;  r.m[5] = u.y;  r.m[9]  = u.z;  r.m[13] = -u.dot(eye);
        r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z; r.m[14] = f.dot(eye);
        return r;
    }
};

struct ColorRGBA {
    float r{1.0f};
    float g{1.0f};
    float b{1.0f};
    float a{1.0f};

    static ColorRGBA fromHex(const std::string& hex, ColorRGBA fallback = {0.0f, 0.9f, 1.0f, 1.0f}) noexcept {
        if (hex.empty() || hex[0] != '#') return fallback;
        auto hexVal = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
            if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
            return -1;
        };
        auto byteAt = [&](std::size_t idx, float& out) -> bool {
            const int hi = hexVal(hex[idx]);
            const int lo = hexVal(hex[idx + 1]);
            if (hi < 0 || lo < 0) return false;
            out = static_cast<float>((hi << 4) | lo) / 255.0f;
            return true;
        };
        if (hex.size() != 7 && hex.size() != 9) return fallback;
        ColorRGBA out = fallback;
        if (!byteAt(1, out.r) || !byteAt(3, out.g) || !byteAt(5, out.b)) return fallback;
        if (hex.size() == 9) {
            if (!byteAt(7, out.a)) return fallback;
        } else {
            out.a = 1.0f;
        }
        return out;
    }
};

} // namespace nexus::render
