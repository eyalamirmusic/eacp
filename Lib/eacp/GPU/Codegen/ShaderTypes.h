#pragma once

#include <string_view>

namespace eacp::GPU
{
// The value types the shader EDSL understands. Inputs, varyings and expression
// results are all described with these, and they spell identically in MSL and
// HLSL ("float2" etc.) but for the non-square matrices, so the emitters share
// one type vocabulary. UInt exists
// for the compute thread id and the element count it is checked against; it is
// never a vertex attribute. Int is what indexes an array and what the operators
// no float has - %, the bitwise set and the shifts - are defined on; unlike UInt
// it is signed, which is what a coordinate truncated towards zero needs. Bool is
// what a comparison yields and what a branch or a select tests; like UInt it
// never crosses from the CPU.
//
// UInt, Int and Bool have vectors of their own because a comparison of two
// vectors is componentwise in both languages - it yields a bool of the same
// width, which any() or all() then collapses - and because a shader working on a
// grid counts its cell as a pair of integers. An integer vector, signed or
// unsigned, crosses from the CPU like its scalar does; a boolean one does not,
// like the scalar does not.
//
// Half and its vectors and matrices are WGSL's f16, a float family of its own:
// the same operators and built-ins as Float, crossed into and out of
// explicitly, never mixed with it. They come after every other type so the
// order of the ones before them, which loops over the enum walk, is unchanged.
enum class ValueType
{
    Float,
    Float2,
    Float3,
    Float4,
    Float2x2,
    Float3x3,
    Float4x4,
    Float2x3,
    Float2x4,
    Float3x2,
    Float3x4,
    Float4x2,
    Float4x3,
    UInt,
    UInt2,
    UInt3,
    UInt4,
    Int,
    Int2,
    Int3,
    Int4,
    Bool,
    Bool2,
    Bool3,
    Bool4,
    Half,
    Half2,
    Half3,
    Half4,
    Half2x2,
    Half3x3,
    Half4x4,
    Half2x3,
    Half2x4,
    Half3x2,
    Half3x4,
    Half4x2,
    Half4x3,

    // A struct the shader declares (ShaderStruct.h). Which one is the node's,
    // the variable's or the storage slot's struct id, never this alone. It is
    // in no family and sits past lastValueType, so the loops over the value
    // types never meet it.
    Struct
};

inline constexpr auto lastValueType = ValueType::Half4x3;

// The f16 family, matrices included.
constexpr bool isHalf(ValueType type)
{
    return static_cast<int>(type) >= static_cast<int>(ValueType::Half)
           && static_cast<int>(type) <= static_cast<int>(lastValueType);
}

// The float matrices, WGSL's matCxR: C columns of R rows each, named columns
// first as MSL and GLSL name them (Float2x3 is two Float3 columns). They share
// every rule that separates a matrix from a vector: built from columns,
// multiplied with mul() on HLSL, and transposed at construction there. HLSL
// names the rows first, so its spelling of a non-square one is the other way
// round (hlslTypeName). The half matrices are the same shapes over f16.
constexpr int matrixColumns(ValueType type)
{
    switch (type)
    {
        case ValueType::Float2x2:
        case ValueType::Float2x3:
        case ValueType::Float2x4:
        case ValueType::Half2x2:
        case ValueType::Half2x3:
        case ValueType::Half2x4:
            return 2;
        case ValueType::Float3x3:
        case ValueType::Float3x2:
        case ValueType::Float3x4:
        case ValueType::Half3x3:
        case ValueType::Half3x2:
        case ValueType::Half3x4:
            return 3;
        case ValueType::Float4x4:
        case ValueType::Float4x2:
        case ValueType::Float4x3:
        case ValueType::Half4x4:
        case ValueType::Half4x2:
        case ValueType::Half4x3:
            return 4;
        default:
            return 0;
    }
}

constexpr int matrixRows(ValueType type)
{
    switch (type)
    {
        case ValueType::Float2x2:
        case ValueType::Float3x2:
        case ValueType::Float4x2:
        case ValueType::Half2x2:
        case ValueType::Half3x2:
        case ValueType::Half4x2:
            return 2;
        case ValueType::Float3x3:
        case ValueType::Float2x3:
        case ValueType::Float4x3:
        case ValueType::Half3x3:
        case ValueType::Half2x3:
        case ValueType::Half4x3:
            return 3;
        case ValueType::Float4x4:
        case ValueType::Float2x4:
        case ValueType::Float3x4:
        case ValueType::Half4x4:
        case ValueType::Half2x4:
        case ValueType::Half3x4:
            return 4;
        default:
            return 0;
    }
}

constexpr bool isMatrix(ValueType type)
{
    return matrixColumns(type) > 0;
}

// The width of a square matrix's columns, and the number of them; 0 for a
// non-square one, which has no single order.
int matrixOrder(ValueType type);

// The float vector of a width from 1 to 4: a matrix's column, or its row.
ValueType floatVectorOf(int width);

// Its f16 sibling.
ValueType halfVectorOf(int width);

// The matrix of `columns` columns of `rows` rows, both 2 to 4, over f32 or f16.
ValueType matrixOf(int columns, int rows, bool half = false);

ValueType transposedMatrix(ValueType type);

// The vector one column of a matrix is.
ValueType matrixColumnType(ValueType type);

constexpr int componentCount(ValueType type)
{
    switch (type)
    {
        case ValueType::Float:
        case ValueType::UInt:
        case ValueType::Int:
        case ValueType::Bool:
        case ValueType::Half:
            return 1;
        case ValueType::Float2:
        case ValueType::UInt2:
        case ValueType::Int2:
        case ValueType::Bool2:
        case ValueType::Half2:
            return 2;
        case ValueType::Float3:
        case ValueType::UInt3:
        case ValueType::Int3:
        case ValueType::Bool3:
        case ValueType::Half3:
            return 3;
        case ValueType::Float4:
        case ValueType::UInt4:
        case ValueType::Int4:
        case ValueType::Bool4:
        case ValueType::Half4:
            return 4;
        case ValueType::Float2x2:
        case ValueType::Float3x3:
        case ValueType::Float4x4:
        case ValueType::Float2x3:
        case ValueType::Float2x4:
        case ValueType::Float3x2:
        case ValueType::Float3x4:
        case ValueType::Float4x2:
        case ValueType::Float4x3:
        case ValueType::Half2x2:
        case ValueType::Half3x3:
        case ValueType::Half4x4:
        case ValueType::Half2x3:
        case ValueType::Half2x4:
        case ValueType::Half3x2:
        case ValueType::Half3x4:
        case ValueType::Half4x2:
        case ValueType::Half4x3:
            return matrixColumns(type) * matrixRows(type);
        case ValueType::Struct:
            return 0;
    }

    return 1;
}

// The same shape in the other float family: Half3 for Float3, Float2x3 for
// Half2x3. Anything outside the two families maps to itself.
ValueType halfEquivalent(ValueType type);
ValueType floatEquivalent(ValueType type);

// Which of the three vocabularies outside float arithmetic a type belongs to -
// the unsigned integers, the signed ones, the booleans - each crossed into
// explicitly. Asked by the uniform block, which takes the two integer families
// and refuses the boolean one, and by the operator sets, which are defined per
// family.
constexpr bool isUnsignedInteger(ValueType type)
{
    return type == ValueType::UInt || type == ValueType::UInt2
           || type == ValueType::UInt3 || type == ValueType::UInt4;
}

constexpr bool isSignedInteger(ValueType type)
{
    return type == ValueType::Int || type == ValueType::Int2
           || type == ValueType::Int3 || type == ValueType::Int4;
}

constexpr bool isBoolean(ValueType type)
{
    return type == ValueType::Bool || type == ValueType::Bool2
           || type == ValueType::Bool3 || type == ValueType::Bool4;
}

int byteSize(ValueType type);

// WGSL's storage layout, which an std430 block shares: AlignOf and SizeOf of
// a value in a storage buffer or a struct held in one. A scalar is its own
// size, two bytes for f16 and four otherwise; a two- and a four-vector are
// aligned to their size and a three-vector to the four-vector's, with its
// size still three scalars; a matrix is its columns, each at a stride of the
// column vector's alignment.
constexpr int storageRoundUp(int value, int multiple)
{
    return (value + multiple - 1) / multiple * multiple;
}

constexpr int storageScalarBytes(ValueType type)
{
    return isHalf(type) ? 2 : 4;
}

constexpr int storageVectorAlignment(int width, int scalarBytes)
{
    return (width == 3 ? 4 : width) * scalarBytes;
}

constexpr int storageAlignment(ValueType type)
{
    auto width = isMatrix(type) ? matrixRows(type) : componentCount(type);
    return storageVectorAlignment(width, storageScalarBytes(type));
}

constexpr int storageColumnStride(ValueType type)
{
    return storageVectorAlignment(matrixRows(type), storageScalarBytes(type));
}

constexpr int storageSize(ValueType type)
{
    if (isMatrix(type))
        return matrixColumns(type) * storageColumnStride(type);

    return componentCount(type) * storageScalarBytes(type);
}

// Where component `component` of a value sits from the value's start: a
// matrix's run column by column, each column at its stride.
int storageComponentOffset(ValueType type, int component);

const char* typeName(ValueType type);
const char* glslTypeName(ValueType type);

constexpr const char* wgslTypeName(ValueType type)
{
    switch (type)
    {
        case ValueType::Float:
            return "f32";
        case ValueType::Float2:
            return "vec2<f32>";
        case ValueType::Float3:
            return "vec3<f32>";
        case ValueType::Float4:
            return "vec4<f32>";
        case ValueType::Float2x2:
            return "mat2x2<f32>";
        case ValueType::Float3x3:
            return "mat3x3<f32>";
        case ValueType::Float4x4:
            return "mat4x4<f32>";
        case ValueType::Float2x3:
            return "mat2x3<f32>";
        case ValueType::Float2x4:
            return "mat2x4<f32>";
        case ValueType::Float3x2:
            return "mat3x2<f32>";
        case ValueType::Float3x4:
            return "mat3x4<f32>";
        case ValueType::Float4x2:
            return "mat4x2<f32>";
        case ValueType::Float4x3:
            return "mat4x3<f32>";
        case ValueType::UInt:
            return "u32";
        case ValueType::UInt2:
            return "vec2<u32>";
        case ValueType::UInt3:
            return "vec3<u32>";
        case ValueType::UInt4:
            return "vec4<u32>";
        case ValueType::Int:
            return "i32";
        case ValueType::Int2:
            return "vec2<i32>";
        case ValueType::Int3:
            return "vec3<i32>";
        case ValueType::Int4:
            return "vec4<i32>";
        case ValueType::Bool:
            return "bool";
        case ValueType::Bool2:
            return "vec2<bool>";
        case ValueType::Bool3:
            return "vec3<bool>";
        case ValueType::Bool4:
            return "vec4<bool>";
        case ValueType::Half:
            return "f16";
        case ValueType::Half2:
            return "vec2<f16>";
        case ValueType::Half3:
            return "vec3<f16>";
        case ValueType::Half4:
            return "vec4<f16>";
        case ValueType::Half2x2:
            return "mat2x2<f16>";
        case ValueType::Half3x3:
            return "mat3x3<f16>";
        case ValueType::Half4x4:
            return "mat4x4<f16>";
        case ValueType::Half2x3:
            return "mat2x3<f16>";
        case ValueType::Half2x4:
            return "mat2x4<f16>";
        case ValueType::Half3x2:
            return "mat3x2<f16>";
        case ValueType::Half3x4:
            return "mat3x4<f16>";
        case ValueType::Half4x2:
            return "mat4x2<f16>";
        case ValueType::Half4x3:
            return "mat4x3<f16>";
        case ValueType::Struct:
            return "struct";
    }

    return "f32";
}

// HLSL names a matrix rows first: MSL's float2x3, two columns of three rows,
// is HLSL's float3x2. Every other type is spelled as typeName spells it - but
// for the f16 family, which HLSL holds in float (FXC's SM5 has no 16-bit type
// that stores), so a Half3 is a float3 there and a Half2x3 a float3x2.
const char* hlslTypeName(ValueType type);

// A constructor-style cast is a call under the target's canonical type name.
const char* glslTypeNameFor(std::string_view canonicalName);

constexpr const char* wgslTypeNameFor(std::string_view canonicalName)
{
    for (auto raw = 0; raw <= static_cast<int>(lastValueType); ++raw)
    {
        auto type = static_cast<ValueType>(raw);

        if (canonicalName == typeName(type))
            return wgslTypeName(type);
    }

    return nullptr;
}

// The HLSL spelling of the same cast: a conversion to Half3 is one to float3,
// which the emitter then rounds to f16.
const char* hlslTypeNameFor(std::string_view canonicalName);
} // namespace eacp::GPU
