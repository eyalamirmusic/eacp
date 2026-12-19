#pragma once

#include "../Common.h"

namespace eacp::GPU
{
enum class VertexFormat
{
    Float,
    Float2,
    Float3,
    Float4,

    // Packed formats widen to a float as the vertex is fetched. Below 32 bits
    // there are no three-component formats: pad to four.
    UByte4Norm, // 4 bytes -> Float4; 0..255 maps onto 0..1
    Half2, // 4 bytes -> Float2
    Half4, // 8 bytes -> Float4
    Short2Norm, // 4 bytes -> Float2; -32767..32767 maps onto -1..1
    Short4Norm, // 8 bytes -> Float4

    // A format without Norm must be declared an integer (uint or int) in the
    // shader. Missing components read as 0 for y and z and 1 for w.
    UByte, // 1 byte -> uint
    UByte2, // 2 bytes -> uint2
    UByte4, // 4 bytes -> uint4
    UByteNorm, // 1 byte -> Float; 0..255 maps onto 0..1
    UByte2Norm, // 2 bytes -> Float2
    Byte, // 1 byte -> int
    Byte2, // 2 bytes -> int2
    Byte4, // 4 bytes -> int4
    ByteNorm, // 1 byte -> Float; -127..127 maps onto -1..1
    Byte2Norm, // 2 bytes -> Float2
    Byte4Norm, // 4 bytes -> Float4
    UShort, // 2 bytes -> uint
    UShort2, // 4 bytes -> uint2
    UShort4, // 8 bytes -> uint4
    UShortNorm, // 2 bytes -> Float; 0..65535 maps onto 0..1
    UShort2Norm, // 4 bytes -> Float2
    UShort4Norm, // 8 bytes -> Float4
    Short, // 2 bytes -> int
    Short2, // 4 bytes -> int2
    Short4, // 8 bytes -> int4
    ShortNorm, // 2 bytes -> Float
    Half, // 2 bytes -> Float

    // x, y and z in ten bits each from the lowest bit, w in the top two.
    UInt1010102Norm, // 4 bytes -> Float4

    UInt, // 4 bytes -> uint
    UInt2, // 8 bytes -> uint2
    UInt3, // 12 bytes -> uint3
    UInt4, // 16 bytes -> uint4
    Int, // 4 bytes -> int
    Int2, // 8 bytes -> int2
    Int3, // 12 bytes -> int3
    Int4 // 16 bytes -> int4
};

bool isIntegerVertexFormat(VertexFormat format);

constexpr int bytesPerAttribute(VertexFormat format)
{
    switch (format)
    {
        case VertexFormat::Float:
            return 4;
        case VertexFormat::Float2:
            return 8;
        case VertexFormat::Float3:
            return 12;
        case VertexFormat::Float4:
            return 16;
        case VertexFormat::UByte4Norm:
            return 4;
        case VertexFormat::Half2:
            return 4;
        case VertexFormat::Half4:
            return 8;
        case VertexFormat::Short2Norm:
            return 4;
        case VertexFormat::Short4Norm:
            return 8;
        case VertexFormat::UByte:
        case VertexFormat::UByteNorm:
        case VertexFormat::Byte:
        case VertexFormat::ByteNorm:
            return 1;
        case VertexFormat::UByte2:
        case VertexFormat::UByte2Norm:
        case VertexFormat::Byte2:
        case VertexFormat::Byte2Norm:
        case VertexFormat::UShort:
        case VertexFormat::UShortNorm:
        case VertexFormat::Short:
        case VertexFormat::ShortNorm:
        case VertexFormat::Half:
            return 2;
        case VertexFormat::UByte4:
        case VertexFormat::Byte4:
        case VertexFormat::Byte4Norm:
        case VertexFormat::UShort2:
        case VertexFormat::UShort2Norm:
        case VertexFormat::Short2:
        case VertexFormat::UInt1010102Norm:
        case VertexFormat::UInt:
        case VertexFormat::Int:
            return 4;
        case VertexFormat::UShort4:
        case VertexFormat::UShort4Norm:
        case VertexFormat::Short4:
        case VertexFormat::UInt2:
        case VertexFormat::Int2:
            return 8;
        case VertexFormat::UInt3:
        case VertexFormat::Int3:
            return 12;
        case VertexFormat::UInt4:
        case VertexFormat::Int4:
            return 16;
    }

    return 0;
}

enum class StepRate
{
    PerVertex,
    PerInstance
};

struct VertexAttribute
{
    VertexFormat format = VertexFormat::Float3;
    int offset = 0;
    int bufferIndex = 0;
};

struct VertexBufferLayout
{
    int stride = 0;
    StepRate stepRate = StepRate::PerVertex;
};

struct VertexLayout
{
    VertexLayout& attribute(VertexFormat format, int offset, int bufferIndex = 0);

    // Slots may be configured in any order.
    VertexLayout& buffer(int bufferIndex,
                         int slotStride,
                         StepRate stepRate = StepRate::PerVertex);

    Vector<VertexAttribute> attributes;

    // Empty means one per-vertex buffer at slot 0 of `stride`.
    Vector<VertexBufferLayout> buffers;

    // Ignored when `buffers` is non-empty.
    int stride = 0;
};
} // namespace eacp::GPU
