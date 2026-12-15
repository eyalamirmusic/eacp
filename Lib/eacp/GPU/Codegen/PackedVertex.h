#pragma once

#include "../Pipeline/VertexLayout.h"
#include "PackedScalars.h"
#include "ShaderValue.h"

#include <cstdint>

// CPU storage types for packed vertex attributes.
//
// vertexInput(&Vertex::field) reads the wire format off the field's C++ type: a
// float[4] member is a Float4 attribute, sixteen bytes of it. That is the right
// default and the wrong storage for most real vertex data, where a colour is
// four bytes, a UV pair is two halves and a normal is a packed triple. Unpacked
// to float everywhere, a typical mesh vertex is roughly twice the size it needs
// to be, and vertex fetch is a real cost in a scene renderer in a way it is not
// in a UI.
//
// Each type below says "this many bytes on the wire, that type in the shader":
// a ShaderValue, which is what define() sees, and a vertexFormat, which is what
// the pipeline is told. The shader body is unchanged and there is no unpacking
// in it - both backends widen the attribute as the vertex is fetched, in
// hardware, for free.
//
//     struct Vertex
//     {
//         float position[2];
//         GPU::Float16x2 uv;    // 4 bytes, Float2 in define()
//         GPU::UNorm8x4 color;  // 4 bytes, Float4 in define()
//     };
//
// Named for what they hold rather than after the VertexFormat entries, which
// keep the graphics-API spelling (UByte4Norm, Half2) that anyone reading a
// Metal or D3D12 table will recognise. The scalar conversions they are built
// on (halfFromFloat and friends) are in PackedScalars.h.
//
// The integer ones at the end are read as integers rather than widened to
// float: a UInt4 in define(), whatever width each component has in the
// buffer. They are what a skinned mesh's joint indices are stored in.

namespace eacp::GPU
{
// The unpacked wire format of a vertex attribute of this shader type: four
// bytes a component, read as the type itself - so an integer attribute is an
// integer format, which is what D3D12 and Vulkan require of an integer input.
// Matrices, booleans and halves are never attributes.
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

// Four bytes, read as 0..1 in the shader. What a vertex colour should be: this
// is the storage ImDrawVert and every mesh format already use, and expanding it
// to four floats costs twelve bytes a vertex to say nothing new.
struct UNorm8x4
{
    using ShaderValue = Float4;
    static constexpr auto vertexFormat = VertexFormat::UByte4Norm;

    static UNorm8x4 fromFloats(float x, float y, float z, float w);

    std::uint8_t values[4] {};
};

// Two and four halves. Half has ten bits of mantissa, so it holds a UV to about
// one part in a thousand - ample across a texture, and not enough for a world
// position, which is why positions stay float.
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

// Signed normalized shorts, read as -1..1. The usual storage for a normal or a
// tangent, where the value is a direction and the range is known.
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

// Four unsigned integers of a byte, two bytes or four bytes each, read whole as
// a UInt4: joint indices, material ids, anything that indexes. A byte holds a
// skeleton of up to 256 joints, which is glTF's UNSIGNED_BYTE JOINTS_0; past
// that, two bytes, glTF's UNSIGNED_SHORT.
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
