#pragma once

#include "Protobuf.h"

namespace eacp::ML::Blob
{
enum class DataType : std::uint32_t
{
    float16 = 1,
    float32 = 2,
    uint8 = 3,
    int8 = 4,
    int32 = 14
};

inline constexpr std::uint64_t alignment = 64;
inline constexpr std::uint64_t headerSize = 64;
inline constexpr std::uint64_t metadataSize = 64;
inline constexpr std::uint32_t storageVersion = 2;
inline constexpr std::uint32_t metadataSentinel = 0xDEADBEEF;

class Writer
{
public:
    Writer();

    // The offset of the entry's metadata record, not of its data.
    std::uint64_t append(DataType type, Span<const std::uint8_t> data);

    int count() const;
    const Bytes& bytes() const;

private:
    void writeUInt32(std::uint32_t value);
    void writeUInt64(std::uint64_t value);
    void patchUInt32(int offset, std::uint32_t value);
    void padToAlignment();

    Bytes out;
    int entries = 0;
};
} // namespace eacp::ML::Blob
