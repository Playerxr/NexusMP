/*****************************************************************************
 *  mta_port — Implémentation open-source GPLv3 de NetBitStreamInterface
 *  Conforme à upstream/mtasa-blue/Shared/sdk/net/bitstream.h
 *****************************************************************************/
#include "mta_port/open_bitstream.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <type_traits>

namespace mta_port::net {

OpenNetBitStream::OpenNetBitStream(unsigned short version)
    : m_version(version) {
    m_buffer.reserve(64);
}

OpenNetBitStream::OpenNetBitStream(const void* data, uint dataSizeBytes, unsigned short version)
    : m_version(version) {
    if (data && dataSizeBytes > 0) {
        const auto* bytes = static_cast<const unsigned char*>(data);
        m_buffer.assign(bytes, bytes + dataSizeBytes);
        m_writeBitOffset = static_cast<std::size_t>(dataSizeBytes) * 8u;
    }
}

void OpenNetBitStream::ensureBitCapacity(std::size_t targetBits) const {
    const std::size_t requiredBytes = (targetBits + 7u) / 8u;
    if (m_buffer.size() < requiredBytes) {
        m_buffer.resize(requiredBytes, 0u);
    }
}

int OpenNetBitStream::GetReadOffsetAsBits() {
    return static_cast<int>(m_readBitOffset);
}

void OpenNetBitStream::SetReadOffsetAsBits(int iOffset) {
    if (iOffset < 0) {
        m_readBitOffset = 0;
    } else {
        m_readBitOffset = std::min(static_cast<std::size_t>(iOffset), m_writeBitOffset);
    }
}

void OpenNetBitStream::Reset() {
    m_buffer.clear();
    m_writeBitOffset = 0;
    m_readBitOffset = 0;
}

void OpenNetBitStream::ResetReadPointer() {
    m_readBitOffset = 0;
}

void OpenNetBitStream::WriteBits(const char* input, unsigned int numbits) {
    if (!input || numbits == 0) {
        return;
    }
    const auto* src = reinterpret_cast<const unsigned char*>(input);
    ensureBitCapacity(m_writeBitOffset + numbits);

    // Fast path when byte-aligned and whole bytes
    if ((m_writeBitOffset & 7u) == 0u && (numbits & 7u) == 0u) {
        const std::size_t byteCount = numbits / 8u;
        std::memcpy(m_buffer.data() + (m_writeBitOffset / 8u), src, byteCount);
        m_writeBitOffset += numbits;
        return;
    }

    for (unsigned int i = 0; i < numbits; ++i) {
        const unsigned char bit = (src[i >> 3u] >> (i & 7u)) & 1u;
        const std::size_t dstByte = m_writeBitOffset >> 3u;
        const unsigned int dstBit = static_cast<unsigned int>(m_writeBitOffset & 7u);
        if (bit) {
            m_buffer[dstByte] |= static_cast<unsigned char>(1u << dstBit);
        } else {
            m_buffer[dstByte] &= static_cast<unsigned char>(~(1u << dstBit));
        }
        ++m_writeBitOffset;
    }
}

void OpenNetBitStream::WriteBit(bool input) {
    ensureBitCapacity(m_writeBitOffset + 1u);
    const std::size_t dstByte = m_writeBitOffset >> 3u;
    const unsigned int dstBit = static_cast<unsigned int>(m_writeBitOffset & 7u);
    if (input) {
        m_buffer[dstByte] |= static_cast<unsigned char>(1u << dstBit);
    } else {
        m_buffer[dstByte] &= static_cast<unsigned char>(~(1u << dstBit));
    }
    ++m_writeBitOffset;
}

bool OpenNetBitStream::ReadBits(char* output, unsigned int numbits) {
    if (numbits == 0) {
        return true;
    }
    if (!output || m_readBitOffset + numbits > m_writeBitOffset) {
        return false;
    }
    auto* dst = reinterpret_cast<unsigned char*>(output);

    // Fast path when byte-aligned and whole bytes
    if ((m_readBitOffset & 7u) == 0u && (numbits & 7u) == 0u) {
        const std::size_t byteCount = numbits / 8u;
        std::memcpy(dst, m_buffer.data() + (m_readBitOffset / 8u), byteCount);
        m_readBitOffset += numbits;
        return true;
    }

    const std::size_t outBytes = (numbits + 7u) / 8u;
    std::memset(dst, 0, outBytes);

    for (unsigned int i = 0; i < numbits; ++i) {
        const std::size_t srcByte = m_readBitOffset >> 3u;
        const unsigned int srcBit = static_cast<unsigned int>(m_readBitOffset & 7u);
        const unsigned char bit = (m_buffer[srcByte] >> srcBit) & 1u;
        if (bit) {
            dst[i >> 3u] |= static_cast<unsigned char>(1u << (i & 7u));
        }
        ++m_readBitOffset;
    }
    return true;
}

bool OpenNetBitStream::ReadBit() {
    if (m_readBitOffset >= m_writeBitOffset) {
        return false;
    }
    const std::size_t srcByte = m_readBitOffset >> 3u;
    const unsigned int srcBit = static_cast<unsigned int>(m_readBitOffset & 7u);
    const bool bit = ((m_buffer[srcByte] >> srcBit) & 1u) != 0u;
    ++m_readBitOffset;
    return bit;
}

template <typename T>
void OpenNetBitStream::writePod(const T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    WriteBits(reinterpret_cast<const char*>(&value), static_cast<unsigned int>(sizeof(T) * 8u));
}

template <typename T>
bool OpenNetBitStream::readPod(T& out) {
    static_assert(std::is_trivially_copyable_v<T>);
    return ReadBits(reinterpret_cast<char*>(&out), static_cast<unsigned int>(sizeof(T) * 8u));
}

void OpenNetBitStream::Write(const unsigned char& input) { writePod(input); }
void OpenNetBitStream::Write(const char& input) { writePod(input); }
void OpenNetBitStream::Write(const unsigned short& input) { writePod(input); }
void OpenNetBitStream::Write(const short& input) { writePod(input); }
void OpenNetBitStream::Write(const unsigned int& input) { writePod(input); }
void OpenNetBitStream::Write(const int& input) { writePod(input); }
void OpenNetBitStream::Write(const float& input) { writePod(input); }
void OpenNetBitStream::Write(const double& input) { writePod(input); }

void OpenNetBitStream::Write(const char* input, int numberOfBytes) {
    if (!input || numberOfBytes <= 0) {
        return;
    }
    WriteBits(input, static_cast<unsigned int>(numberOfBytes) * 8u);
}

void OpenNetBitStream::Write(const ISyncStructure* syncStruct) {
    if (syncStruct) {
        syncStruct->Write(*this);
    }
}

template <typename T>
void OpenNetBitStream::writeCompressedUnsigned(T value) {
    static_assert(std::is_unsigned_v<T>);
    constexpr std::size_t byteCount = sizeof(T);
    const auto* bytes = reinterpret_cast<const unsigned char*>(&value);
    // Compact zero-byte prefix coding (RakNet-style leading-zero compression)
    std::size_t currentByte = byteCount - 1u;
    while (currentByte > 0u) {
        if (bytes[currentByte] == 0u) {
            WriteBit(true);
        } else {
            WriteBit(false);
            WriteBits(reinterpret_cast<const char*>(bytes), static_cast<unsigned int>((currentByte + 1u) * 8u));
            return;
        }
        --currentByte;
    }
    // Final lowest byte: compress high nibble if 0
    if ((bytes[0] & 0xF0u) == 0u) {
        WriteBit(true);
        WriteBits(reinterpret_cast<const char*>(bytes), 4u);
    } else {
        WriteBit(false);
        WriteBits(reinterpret_cast<const char*>(bytes), 8u);
    }
}

template <typename T>
bool OpenNetBitStream::readCompressedUnsigned(T& out) {
    static_assert(std::is_unsigned_v<T>);
    out = 0;
    constexpr std::size_t byteCount = sizeof(T);
    auto* bytes = reinterpret_cast<unsigned char*>(&out);
    std::size_t currentByte = byteCount - 1u;
    while (currentByte > 0u) {
        bool zeroByte = false;
        if (!ReadBit(zeroByte)) {
            return false;
        }
        if (zeroByte) {
            bytes[currentByte] = 0u;
        } else {
            return ReadBits(reinterpret_cast<char*>(bytes), static_cast<unsigned int>((currentByte + 1u) * 8u));
        }
        --currentByte;
    }
    bool halfZero = false;
    if (!ReadBit(halfZero)) {
        return false;
    }
    if (halfZero) {
        return ReadBits(reinterpret_cast<char*>(bytes), 4u);
    }
    return ReadBits(reinterpret_cast<char*>(bytes), 8u);
}

void OpenNetBitStream::WriteCompressed(const unsigned char& input) { writeCompressedUnsigned(input); }
void OpenNetBitStream::WriteCompressed(const char& input) {
    writeCompressedUnsigned(static_cast<unsigned char>(input));
}
void OpenNetBitStream::WriteCompressed(const unsigned short& input) { writeCompressedUnsigned(input); }
void OpenNetBitStream::WriteCompressed(const short& input) {
    writeCompressedUnsigned(static_cast<unsigned short>(input));
}
void OpenNetBitStream::WriteCompressed(const unsigned int& input) { writeCompressedUnsigned(input); }
void OpenNetBitStream::WriteCompressed(const int& input) {
    writeCompressedUnsigned(static_cast<unsigned int>(input));
}
void OpenNetBitStream::WriteCompressed(const float& input) { writePod(input); }
void OpenNetBitStream::WriteCompressed(const double& input) { writePod(input); }

void OpenNetBitStream::WriteNormVector(float x, float y, float z) {
    WriteBit(x < 0.0f);
    WriteBit(y < 0.0f);
    WriteBit(z < 0.0f);
    const auto qx = static_cast<unsigned short>(std::clamp(std::abs(x), 0.0f, 1.0f) * 32767.0f);
    const auto qy = static_cast<unsigned short>(std::clamp(std::abs(y), 0.0f, 1.0f) * 32767.0f);
    const auto qz = static_cast<unsigned short>(std::clamp(std::abs(z), 0.0f, 1.0f) * 32767.0f);
    Write(qx);
    Write(qy);
    Write(qz);
}

void OpenNetBitStream::WriteVector(float x, float y, float z) {
    const float mag = std::sqrt(x * x + y * y + z * z);
    Write(mag);
    if (mag > 0.00001f) {
        WriteNormVector(x / mag, y / mag, z / mag);
    }
}

void OpenNetBitStream::WriteNormQuat(float w, float x, float y, float z) {
    WriteBit(w < 0.0f);
    WriteBit(x < 0.0f);
    WriteBit(y < 0.0f);
    WriteBit(z < 0.0f);
    const auto qx = static_cast<unsigned short>(std::clamp(std::abs(x), 0.0f, 1.0f) * 65535.0f);
    const auto qy = static_cast<unsigned short>(std::clamp(std::abs(y), 0.0f, 1.0f) * 65535.0f);
    const auto qz = static_cast<unsigned short>(std::clamp(std::abs(z), 0.0f, 1.0f) * 65535.0f);
    Write(qx);
    Write(qy);
    Write(qz);
}

void OpenNetBitStream::WriteOrthMatrix(
    float m00, float m01, float m02,
    float m10, float m11, float m12,
    float m20, float m21, float m22) {
    Write(m00); Write(m01); Write(m02);
    Write(m10); Write(m11); Write(m12);
    Write(m20); Write(m21); Write(m22);
}

bool OpenNetBitStream::Read(unsigned char& output) { return readPod(output); }
bool OpenNetBitStream::Read(char& output) { return readPod(output); }
bool OpenNetBitStream::Read(unsigned short& output) { return readPod(output); }
bool OpenNetBitStream::Read(short& output) { return readPod(output); }
bool OpenNetBitStream::Read(unsigned int& output) { return readPod(output); }
bool OpenNetBitStream::Read(int& output) { return readPod(output); }
bool OpenNetBitStream::Read(float& output) { return readPod(output); }
bool OpenNetBitStream::Read(double& output) { return readPod(output); }

bool OpenNetBitStream::Read(char* output, int numberOfBytes) {
    if (numberOfBytes <= 0) {
        return true;
    }
    return ReadBits(output, static_cast<unsigned int>(numberOfBytes) * 8u);
}

bool OpenNetBitStream::Read(ISyncStructure* syncStruct) {
    return syncStruct ? syncStruct->Read(*this) : false;
}

bool OpenNetBitStream::ReadCompressed(unsigned char& output) { return readCompressedUnsigned(output); }
bool OpenNetBitStream::ReadCompressed(char& output) {
    unsigned char tmp = 0;
    if (!readCompressedUnsigned(tmp)) return false;
    output = static_cast<char>(tmp);
    return true;
}
bool OpenNetBitStream::ReadCompressed(unsigned short& output) { return readCompressedUnsigned(output); }
bool OpenNetBitStream::ReadCompressed(short& output) {
    unsigned short tmp = 0;
    if (!readCompressedUnsigned(tmp)) return false;
    output = static_cast<short>(tmp);
    return true;
}
bool OpenNetBitStream::ReadCompressed(unsigned int& output) { return readCompressedUnsigned(output); }
bool OpenNetBitStream::ReadCompressed(int& output) {
    unsigned int tmp = 0;
    if (!readCompressedUnsigned(tmp)) return false;
    output = static_cast<int>(tmp);
    return true;
}
bool OpenNetBitStream::ReadCompressed(float& output) { return readPod(output); }
bool OpenNetBitStream::ReadCompressed(double& output) { return readPod(output); }

bool OpenNetBitStream::ReadNormVector(float& x, float& y, float& z) {
    bool nx = false, ny = false, nz = false;
    unsigned short qx = 0, qy = 0, qz = 0;
    if (!ReadBit(nx) || !ReadBit(ny) || !ReadBit(nz) || !Read(qx) || !Read(qy) || !Read(qz)) {
        return false;
    }
    x = (static_cast<float>(qx) / 32767.0f) * (nx ? -1.0f : 1.0f);
    y = (static_cast<float>(qy) / 32767.0f) * (ny ? -1.0f : 1.0f);
    z = (static_cast<float>(qz) / 32767.0f) * (nz ? -1.0f : 1.0f);
    return true;
}

bool OpenNetBitStream::ReadVector(float& x, float& y, float& z) {
    float mag = 0.0f;
    if (!Read(mag)) return false;
    if (mag <= 0.00001f) {
        x = y = z = 0.0f;
        return true;
    }
    if (!ReadNormVector(x, y, z)) return false;
    x *= mag;
    y *= mag;
    z *= mag;
    return true;
}

bool OpenNetBitStream::ReadNormQuat(float& w, float& x, float& y, float& z) {
    bool nw = false, nx = false, ny = false, nz = false;
    unsigned short qx = 0, qy = 0, qz = 0;
    if (!ReadBit(nw) || !ReadBit(nx) || !ReadBit(ny) || !ReadBit(nz) || !Read(qx) || !Read(qy) || !Read(qz)) {
        return false;
    }
    x = (static_cast<float>(qx) / 65535.0f) * (nx ? -1.0f : 1.0f);
    y = (static_cast<float>(qy) / 65535.0f) * (ny ? -1.0f : 1.0f);
    z = (static_cast<float>(qz) / 65535.0f) * (nz ? -1.0f : 1.0f);
    const float rem = std::max(0.0f, 1.0f - (x * x + y * y + z * z));
    w = std::sqrt(rem) * (nw ? -1.0f : 1.0f);
    return true;
}

bool OpenNetBitStream::ReadOrthMatrix(
    float& m00, float& m01, float& m02,
    float& m10, float& m11, float& m12,
    float& m20, float& m21, float& m22) {
    return Read(m00) && Read(m01) && Read(m02) &&
           Read(m10) && Read(m11) && Read(m12) &&
           Read(m20) && Read(m21) && Read(m22);
}

int OpenNetBitStream::GetNumberOfBitsUsed() const {
    return static_cast<int>(m_writeBitOffset);
}

int OpenNetBitStream::GetNumberOfBytesUsed() const {
    return static_cast<int>((m_writeBitOffset + 7u) / 8u);
}

int OpenNetBitStream::GetNumberOfUnreadBits() const {
    return m_readBitOffset <= m_writeBitOffset
        ? static_cast<int>(m_writeBitOffset - m_readBitOffset)
        : 0;
}

void OpenNetBitStream::AlignWriteToByteBoundary() const {
    const std::size_t rem = m_writeBitOffset & 7u;
    if (rem != 0u) {
        m_writeBitOffset += (8u - rem);
        ensureBitCapacity(m_writeBitOffset);
    }
}

void OpenNetBitStream::AlignReadToByteBoundary() const {
    const std::size_t rem = m_readBitOffset & 7u;
    if (rem != 0u) {
        m_readBitOffset = std::min(m_readBitOffset + (8u - rem), m_writeBitOffset);
    }
}

unsigned char* OpenNetBitStream::GetData() const {
    return m_buffer.empty() ? nullptr : m_buffer.data();
}

unsigned short OpenNetBitStream::Version() const {
    return m_version;
}

}  // namespace mta_port::net
