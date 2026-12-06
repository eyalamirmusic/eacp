#pragma once

#include <array>
#include <cstddef>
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

// Which of the vocabularies a type belongs to: the two float families, the
// unsigned integers, the signed ones and the booleans, each crossed into
// explicitly. A struct is in none.
enum class ValueFamily : unsigned char
{
    Float,
    UInt,
    Int,
    Bool,
    Half,
    None
};

// A vector is one column of `rows` components, a matrix `columns` of them.
// The spellings are MSL's, GLSL's, HLSL's (see hlslTypeName) and WGSL's.
struct ValueTypeTraits
{
    ValueType type;
    ValueFamily family;
    int columns;
    int rows;
    const char* name;
    const char* glslName;
    const char* hlslName;
    const char* wgslName;
};

inline constexpr auto valueTypeCount =
    static_cast<std::size_t>(ValueType::Struct) + 1;

// One row per ValueType, in the enum's order. HLSL holds the f16 family in
// float and names a matrix rows first.
inline constexpr auto valueTypeTable = []
{
    using enum ValueType;
    using F = ValueFamily;

    return std::array<ValueTypeTraits, valueTypeCount> {{
        {Float, F::Float, 1, 1, "float", "float", "float", "f32"},
        {Float2, F::Float, 1, 2, "float2", "vec2", "float2", "vec2<f32>"},
        {Float3, F::Float, 1, 3, "float3", "vec3", "float3", "vec3<f32>"},
        {Float4, F::Float, 1, 4, "float4", "vec4", "float4", "vec4<f32>"},
        {Float2x2, F::Float, 2, 2, "float2x2", "mat2", "float2x2", "mat2x2<f32>"},
        {Float3x3, F::Float, 3, 3, "float3x3", "mat3", "float3x3", "mat3x3<f32>"},
        {Float4x4, F::Float, 4, 4, "float4x4", "mat4", "float4x4", "mat4x4<f32>"},
        {Float2x3, F::Float, 2, 3, "float2x3", "mat2x3", "float3x2", "mat2x3<f32>"},
        {Float2x4, F::Float, 2, 4, "float2x4", "mat2x4", "float4x2", "mat2x4<f32>"},
        {Float3x2, F::Float, 3, 2, "float3x2", "mat3x2", "float2x3", "mat3x2<f32>"},
        {Float3x4, F::Float, 3, 4, "float3x4", "mat3x4", "float4x3", "mat3x4<f32>"},
        {Float4x2, F::Float, 4, 2, "float4x2", "mat4x2", "float2x4", "mat4x2<f32>"},
        {Float4x3, F::Float, 4, 3, "float4x3", "mat4x3", "float3x4", "mat4x3<f32>"},
        {UInt, F::UInt, 1, 1, "uint", "uint", "uint", "u32"},
        {UInt2, F::UInt, 1, 2, "uint2", "uvec2", "uint2", "vec2<u32>"},
        {UInt3, F::UInt, 1, 3, "uint3", "uvec3", "uint3", "vec3<u32>"},
        {UInt4, F::UInt, 1, 4, "uint4", "uvec4", "uint4", "vec4<u32>"},
        {Int, F::Int, 1, 1, "int", "int", "int", "i32"},
        {Int2, F::Int, 1, 2, "int2", "ivec2", "int2", "vec2<i32>"},
        {Int3, F::Int, 1, 3, "int3", "ivec3", "int3", "vec3<i32>"},
        {Int4, F::Int, 1, 4, "int4", "ivec4", "int4", "vec4<i32>"},
        {Bool, F::Bool, 1, 1, "bool", "bool", "bool", "bool"},
        {Bool2, F::Bool, 1, 2, "bool2", "bvec2", "bool2", "vec2<bool>"},
        {Bool3, F::Bool, 1, 3, "bool3", "bvec3", "bool3", "vec3<bool>"},
        {Bool4, F::Bool, 1, 4, "bool4", "bvec4", "bool4", "vec4<bool>"},
        {Half, F::Half, 1, 1, "half", "float16_t", "float", "f16"},
        {Half2, F::Half, 1, 2, "half2", "f16vec2", "float2", "vec2<f16>"},
        {Half3, F::Half, 1, 3, "half3", "f16vec3", "float3", "vec3<f16>"},
        {Half4, F::Half, 1, 4, "half4", "f16vec4", "float4", "vec4<f16>"},
        {Half2x2, F::Half, 2, 2, "half2x2", "f16mat2", "float2x2", "mat2x2<f16>"},
        {Half3x3, F::Half, 3, 3, "half3x3", "f16mat3", "float3x3", "mat3x3<f16>"},
        {Half4x4, F::Half, 4, 4, "half4x4", "f16mat4", "float4x4", "mat4x4<f16>"},
        {Half2x3, F::Half, 2, 3, "half2x3", "f16mat2x3", "float3x2", "mat2x3<f16>"},
        {Half2x4, F::Half, 2, 4, "half2x4", "f16mat2x4", "float4x2", "mat2x4<f16>"},
        {Half3x2, F::Half, 3, 2, "half3x2", "f16mat3x2", "float2x3", "mat3x2<f16>"},
        {Half3x4, F::Half, 3, 4, "half3x4", "f16mat3x4", "float4x3", "mat3x4<f16>"},
        {Half4x2, F::Half, 4, 2, "half4x2", "f16mat4x2", "float2x4", "mat4x2<f16>"},
        {Half4x3, F::Half, 4, 3, "half4x3", "f16mat4x3", "float3x4", "mat4x3<f16>"},
        {Struct, F::None, 0, 0, "struct", "struct", "struct", "struct"},
    }};
}();

constexpr bool isValueTypeTableInEnumOrder()
{
    for (auto index = 0; index < static_cast<int>(valueTypeTable.size()); ++index)
        if (valueTypeTable[index].type != static_cast<ValueType>(index))
            return false;

    return true;
}

static_assert(isValueTypeTableInEnumOrder());

constexpr const ValueTypeTraits& getValueTypeTraits(ValueType type)
{
    return valueTypeTable[static_cast<std::size_t>(type)];
}

constexpr ValueFamily getValueFamily(ValueType type)
{
    return getValueTypeTraits(type).family;
}

// The f16 family, matrices included.
constexpr bool isHalf(ValueType type)
{
    return getValueFamily(type) == ValueFamily::Half;
}

// The float matrices, WGSL's matCxR: C columns of R rows each, named columns
// first as MSL and GLSL name them (Float2x3 is two Float3 columns). They share
// every rule that separates a matrix from a vector: built from columns,
// multiplied with mul() on HLSL, and transposed at construction there. HLSL
// names the rows first, so its spelling of a non-square one is the other way
// round (hlslTypeName). The half matrices are the same shapes over f16.
constexpr int matrixColumns(ValueType type)
{
    const auto& traits = getValueTypeTraits(type);
    return traits.columns > 1 ? traits.columns : 0;
}

constexpr int matrixRows(ValueType type)
{
    const auto& traits = getValueTypeTraits(type);
    return traits.columns > 1 ? traits.rows : 0;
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
    const auto& traits = getValueTypeTraits(type);
    return traits.columns * traits.rows;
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
    return getValueFamily(type) == ValueFamily::UInt;
}

constexpr bool isSignedInteger(ValueType type)
{
    return getValueFamily(type) == ValueFamily::Int;
}

constexpr bool isBoolean(ValueType type)
{
    return getValueFamily(type) == ValueFamily::Bool;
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

const char* wgslTypeName(ValueType type);

// HLSL names a matrix rows first: MSL's float2x3, two columns of three rows,
// is HLSL's float3x2. Every other type is spelled as typeName spells it - but
// for the f16 family, which HLSL holds in float (FXC's SM5 has no 16-bit type
// that stores), so a Half3 is a float3 there and a Half2x3 a float3x2.
const char* hlslTypeName(ValueType type);

// A constructor-style cast is a call under the target's canonical type name.
const char* glslTypeNameFor(std::string_view canonicalName);

const char* wgslTypeNameFor(std::string_view canonicalName);

// The HLSL spelling of the same cast: a conversion to Half3 is one to float3,
// which the emitter then rounds to f16.
const char* hlslTypeNameFor(std::string_view canonicalName);
} // namespace eacp::GPU
