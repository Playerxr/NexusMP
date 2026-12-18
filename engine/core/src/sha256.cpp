#include "nexus/core/sha256.hpp"

#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace nexus::core {

namespace {

constexpr std::uint32_t kRoundConstants[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

constexpr std::uint32_t rotr(std::uint32_t x, std::uint32_t n) noexcept {
    return (x >> n) | (x << (32U - n));
}

} // namespace

Sha256::Sha256() noexcept {
    state_[0] = 0x6a09e667U;
    state_[1] = 0xbb67ae85U;
    state_[2] = 0x3c6ef372U;
    state_[3] = 0xa54ff53aU;
    state_[4] = 0x510e527fU;
    state_[5] = 0x9b05688cU;
    state_[6] = 0x1f83d9abU;
    state_[7] = 0x5be0cd19U;
}

void Sha256::transform(const std::uint8_t block[64]) noexcept {
    std::uint32_t w[64]{};
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24U) |
               (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16U) |
               (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8U) |
               (static_cast<std::uint32_t>(block[i * 4 + 3]));
    }
    for (int i = 16; i < 64; ++i) {
        const std::uint32_t s0 = rotr(w[i - 15], 7U) ^ rotr(w[i - 15], 18U) ^ (w[i - 15] >> 3U);
        const std::uint32_t s1 = rotr(w[i - 2], 17U) ^ rotr(w[i - 2], 19U) ^ (w[i - 2] >> 10U);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    std::uint32_t a = state_[0];
    std::uint32_t b = state_[1];
    std::uint32_t c = state_[2];
    std::uint32_t d = state_[3];
    std::uint32_t e = state_[4];
    std::uint32_t f = state_[5];
    std::uint32_t g = state_[6];
    std::uint32_t h = state_[7];

    for (int i = 0; i < 64; ++i) {
        const std::uint32_t S1 = rotr(e, 6U) ^ rotr(e, 11U) ^ rotr(e, 25U);
        const std::uint32_t ch = (e & f) ^ ((~e) & g);
        const std::uint32_t temp1 = h + S1 + ch + kRoundConstants[i] + w[i];
        const std::uint32_t S0 = rotr(a, 2U) ^ rotr(a, 13U) ^ rotr(a, 22U);
        const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        const std::uint32_t temp2 = S0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }

    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
}

void Sha256::update(const std::uint8_t* data, std::size_t len) noexcept {
    for (std::size_t i = 0; i < len; ++i) {
        buffer_[bufferLen_++] = data[i];
        if (bufferLen_ == 64) {
            transform(buffer_);
            bitCount_ += 512;
            bufferLen_ = 0;
        }
    }
}

void Sha256::update(std::string_view text) noexcept {
    update(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
}

Sha256::Digest Sha256::finalize() noexcept {
    const std::uint64_t totalBits = bitCount_ + static_cast<std::uint64_t>(bufferLen_) * 8ULL;

    buffer_[bufferLen_++] = 0x80U;
    if (bufferLen_ > 56) {
        while (bufferLen_ < 64) {
            buffer_[bufferLen_++] = 0x00U;
        }
        transform(buffer_);
        bufferLen_ = 0;
    }
    while (bufferLen_ < 56) {
        buffer_[bufferLen_++] = 0x00U;
    }

    for (int i = 7; i >= 0; --i) {
        buffer_[bufferLen_++] = static_cast<std::uint8_t>((totalBits >> (i * 8)) & 0xFFU);
    }
    transform(buffer_);

    Digest out{};
    for (int i = 0; i < 8; ++i) {
        out[i * 4]     = static_cast<std::uint8_t>((state_[i] >> 24U) & 0xFFU);
        out[i * 4 + 1] = static_cast<std::uint8_t>((state_[i] >> 16U) & 0xFFU);
        out[i * 4 + 2] = static_cast<std::uint8_t>((state_[i] >> 8U) & 0xFFU);
        out[i * 4 + 3] = static_cast<std::uint8_t>(state_[i] & 0xFFU);
    }
    return out;
}

std::string Sha256::hashHex(const std::uint8_t* data, std::size_t len) {
    Sha256 sha;
    sha.update(data, len);
    const auto digest = sha.finalize();
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (std::uint8_t b : digest) {
        oss << std::setw(2) << static_cast<int>(b);
    }
    return oss.str();
}

std::string Sha256::hashHex(std::string_view text) {
    return hashHex(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
}

std::string Sha256::hashFileHex(const std::string& filePath, bool* okOut) {
    std::ifstream ifs(filePath, std::ios::binary);
    if (!ifs) {
        if (okOut) *okOut = false;
        return {};
    }
    Sha256 sha;
    char buf[4096];
    while (ifs.read(buf, sizeof(buf)) || ifs.gcount() > 0) {
        sha.update(reinterpret_cast<const std::uint8_t*>(buf), static_cast<std::size_t>(ifs.gcount()));
    }
    if (okOut) *okOut = true;
    const auto digest = sha.finalize();
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (std::uint8_t b : digest) {
        oss << std::setw(2) << static_cast<int>(b);
    }
    return oss.str();
}

} // namespace nexus::core
