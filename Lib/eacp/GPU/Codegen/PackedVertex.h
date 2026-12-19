#pragma once

#include "../Pipeline/VertexLayout.h"
#include "PackedScalars.h"
#include "ShaderValue.h"

#include <cstdint>

namespace eacp::GPU
{
// Four bytes a component; types that are never attributes map to Float4.
constexpr VertexFormat toVertexFormat(ValueType type)
{
    switch (type)
    {
        case ValueType::Float:
            return VertexFormat::Float;
        case ValueType::Float2:
            return VertexFormat::Float2;
        case ValueType::Float3:
            return VertexFormat::Float3;
        case ValueType::UInt:
            return VertexFormat::UInt;
        case ValueType::UInt2:
            return VertexFormat::UInt2;
        case ValueType::UInt3:
            return VertexFormat::UInt3;
        case ValueType::UInt4:
            return VertexFormat::UInt4;
        case ValueType::Int:
            return VertexFormat::Int;
        case ValueType::Int2:
            return VertexFormat::Int2;
        case ValueType::Int3:
            return VertexFormat::Int3;
        case ValueType::Int4:
            return VertexFormat::Int4;
        default:
            return VertexFormat::Float4;
    }
}

// Read as 0..1 in the shader.
struct UNorm8x4
{
    using ShaderValue = Float4;
    static constexpr auto vertexFormat = VertexFormat::UByte4Norm;

    static UNorm8x4 fromFloats(float x, float y, float z, float w);

    std::uint8_t values[4] {};
};

struct Float16x2
{
    using ShaderValue = Float2;
    static constexpr auto vertexFormat = VertexFormat::Half2;

    static Float16x2 from(float x, float y);

    std::uint16_t values[2] {};
};

struct Float16x4
{
    using ShaderValue = Float4;
    static constexpr auto vertexFormat = VertexFormat::Half4;

    static Float16x4 from(float x, float y, float z, float w);

    std::uint16_t values[4] {};
};

// Read as -1..1 in the shader; inputs are clamped to that range.
struct SNorm16x2
{
    using ShaderValue = Float2;
    static constexpr auto vertexFormat = VertexFormat::Short2Norm;

    static SNorm16x2 from(float x, float y);

    std::int16_t values[2] {};
};

struct SNorm16x4
{
    using ShaderValue = Float4;
    static constexpr auto vertexFormat = VertexFormat::Short4Norm;

    static SNorm16x4 from(float x, float y, float z, float w);

    std::int16_t values[4] {};
};

// Read as a UInt4 in the shader, not widened to float.
struct UInt8x4
{
    using ShaderValue = UInt4;
    static constexpr auto vertexFormat = VertexFormat::UByte4;

    std::uint8_t values[4] {};
};

struct UInt16x4
{
    using ShaderValue = UInt4;
    static constexpr auto vertexFormat = VertexFormat::UShort4;

    std::uint16_t values[4] {};
};

struct UInt32x4
{
    using ShaderValue = UInt4;
    static constexpr auto vertexFormat = VertexFormat::UInt4;

    std::uint32_t values[4] {};
};

static_assert(sizeof(UNorm8x4) == bytesPerAttribute(VertexFormat::UByte4Norm));
static_assert(sizeof(UInt8x4) == bytesPerAttribute(VertexFormat::UByte4));
static_assert(sizeof(UInt16x4) == bytesPerAttribute(VertexFormat::UShort4));
static_assert(sizeof(UInt32x4) == bytesPerAttribute(VertexFormat::UInt4));
static_assert(sizeof(Float16x2) == bytesPerAttribute(VertexFormat::Half2));
static_assert(sizeof(Float16x4) == bytesPerAttribute(VertexFormat::Half4));
static_assert(sizeof(SNorm16x2) == bytesPerAttribute(VertexFormat::Short2Norm));
static_assert(sizeof(SNorm16x4) == bytesPerAttribute(VertexFormat::Short4Norm));
} // namespace eacp::GPU
