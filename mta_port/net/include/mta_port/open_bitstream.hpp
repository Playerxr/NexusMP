/*****************************************************************************
 *  mta_port — Implémentation open-source GPLv3 de NetBitStreamInterface
 *  Conforme à upstream/mtasa-blue/Shared/sdk/net/bitstream.h
 *  Remplace le module binaire fermé (netc.dll / net.so) pour Linux & Android.
 *****************************************************************************/
#pragma once

#include <SharedUtil.h>
#include <net/bitstream.h>

#include <cstdint>
#include <vector>

namespace mta_port::net {

class OpenNetBitStream final : public NetBitStreamInterface {
public:
    explicit OpenNetBitStream(
        unsigned short version = static_cast<unsigned short>(eBitStreamVersion::Latest));
    OpenNetBitStream(
        const void* data,
        uint dataSizeBytes,
        unsigned short version = static_cast<unsigned short>(eBitStreamVersion::Latest));
    ~OpenNetBitStream() override = default;

    // Offsets & reset
    int GetReadOffsetAsBits() override;
    void SetReadOffsetAsBits(int iOffset) override;
    void Reset() override;
    void ResetReadPointer() override;

    // Primitive writes
    void Write(const unsigned char& input) override;
    void Write(const char& input) override;
    void Write(const unsigned short& input) override;
    void Write(const short& input) override;
    void Write(const unsigned int& input) override;
    void Write(const int& input) override;
    void Write(const float& input) override;
    void Write(const double& input) override;
    void Write(const char* input, int numberOfBytes) override;
    void Write(const ISyncStructure* syncStruct) override;

    // Compressed writes
    void WriteCompressed(const unsigned char& input) override;
    void WriteCompressed(const char& input) override;
    void WriteCompressed(const unsigned short& input) override;
    void WriteCompressed(const short& input) override;
    void WriteCompressed(const unsigned int& input) override;
    void WriteCompressed(const int& input) override;
    void WriteCompressed(const float& input) override;
    void WriteCompressed(const double& input) override;

    // Bit-level & geometry writes
    void WriteBits(const char* input, unsigned int numbits) override;
    void WriteBit(bool input) override;
    void WriteNormVector(float x, float y, float z) override;
    void WriteVector(float x, float y, float z) override;
    void WriteNormQuat(float w, float x, float y, float z) override;
    void WriteOrthMatrix(
        float m00, float m01, float m02,
        float m10, float m11, float m12,
        float m20, float m21, float m22) override;

    // Primitive reads
    bool Read(unsigned char& output) override;
    bool Read(char& output) override;
    bool Read(unsigned short& output) override;
    bool Read(short& output) override;
    bool Read(unsigned int& output) override;
    bool Read(int& output) override;
    bool Read(float& output) override;
    bool Read(double& output) override;
    bool Read(char* output, int numberOfBytes) override;
    bool Read(ISyncStructure* syncStruct) override;

    // Compressed reads
    bool ReadCompressed(unsigned char& output) override;
    bool ReadCompressed(char& output) override;
    bool ReadCompressed(unsigned short& output) override;
    bool ReadCompressed(short& output) override;
    bool ReadCompressed(unsigned int& output) override;
    bool ReadCompressed(int& output) override;
    bool ReadCompressed(float& output) override;
    bool ReadCompressed(double& output) override;

    // Bit-level & geometry reads
    bool ReadBits(char* output, unsigned int numbits) override;
    bool ReadBit() override;
    bool ReadNormVector(float& x, float& y, float& z) override;
    bool ReadVector(float& x, float& y, float& z) override;
    bool ReadNormQuat(float& w, float& x, float& y, float& z) override;
    bool ReadOrthMatrix(
        float& m00, float& m01, float& m02,
        float& m10, float& m11, float& m12,
        float& m20, float& m21, float& m22) override;

    // Metrics & alignment
    int GetNumberOfBitsUsed() const override;
    int GetNumberOfBytesUsed() const override;
    int GetNumberOfUnreadBits() const override;
    void AlignWriteToByteBoundary() const override;
    void AlignReadToByteBoundary() const override;
    unsigned char* GetData() const override;
    unsigned short Version() const override;

    // Bring base template/convenience overloads into scope (WriteBits<T>, ReadBits<T>, Write(ElementID), etc.)
    using NetBitStreamInterface::Read;
    using NetBitStreamInterface::ReadBit;
    using NetBitStreamInterface::ReadBits;
    using NetBitStreamInterface::ReadCompressed;
    using NetBitStreamInterface::Write;
    using NetBitStreamInterface::WriteBits;
    using NetBitStreamInterface::WriteCompressed;

private:
    template <typename T>
    void writePod(const T& value);

    template <typename T>
    bool readPod(T& out);

    template <typename T>
    void writeCompressedUnsigned(T value);

    template <typename T>
    bool readCompressedUnsigned(T& out);

    void ensureBitCapacity(std::size_t targetBits) const;

    mutable std::vector<unsigned char> m_buffer;
    mutable std::size_t m_writeBitOffset{0};
    mutable std::size_t m_readBitOffset{0};
    unsigned short m_version;
};

}  // namespace mta_port::net
