#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace nexus::core {

class Sha256 {
public:
    using Digest = std::array<std::uint8_t, 32>;

    Sha256() noexcept;

    void update(const std::uint8_t* data, std::size_t len) noexcept;
    void update(std::string_view text) noexcept;
    Digest finalize() noexcept;

    static std::string hashHex(const std::uint8_t* data, std::size_t len);
    static std::string hashHex(std::string_view text);
    static std::string hashFileHex(const std::string& filePath, bool* okOut = nullptr);

private:
    void transform(const std::uint8_t block[64]) noexcept;

    std::uint32_t state_[8]{};
    std::uint64_t bitCount_{0};
    std::uint8_t buffer_[64]{};
    std::size_t bufferLen_{0};
};

} // namespace nexus::core
