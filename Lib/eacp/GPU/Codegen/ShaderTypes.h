#pragma once

#include <array>
#include <cstddef>
#include <string_view>

namespace eacp::GPU
{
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

    // Which struct is the node's, variable's or slot's struct id. Past
    // lastValueType, in no family.
    Struct
};

inline constexpr auto lastValueType = ValueType::Half4x3;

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

// One row per ValueType, in the enum's order.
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

// Matrices included.
constexpr bool isHalf(ValueType type)
{
    return getValueFamily(type) == ValueFamily::Half;
}

// Matrices are named columns first: Float2x3 is two Float3 columns.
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

// 0 for a non-square matrix.
int matrixOrder(ValueType type);

// width is 1 to 4.
ValueType floatVectorOf(int width);

ValueType halfVectorOf(int width);

// columns and rows are 2 to 4.
ValueType matrixOf(int columns, int rows, bool half = false);

ValueType transposedMatrix(ValueType type);

ValueType matrixColumnType(ValueType type);

constexpr int componentCount(ValueType type)
{
    const auto& traits = getValueTypeTraits(type);
    return traits.columns * traits.rows;
}

// Anything outside the two float families maps to itself.
ValueType halfEquivalent(ValueType type);
ValueType floatEquivalent(ValueType type);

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

// WGSL's storage layout, which std430 shares.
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

// In bytes; a matrix's components run column by column.
int storageComponentOffset(ValueType type, int component);

const char* typeName(ValueType type);
const char* glslTypeName(ValueType type);

const char* wgslTypeName(ValueType type);

// Rows first for a matrix (Float2x3 is float3x2); the f16 family is float.
const char* hlslTypeName(ValueType type);

// A constructor-style cast is a call under the target's canonical type name.
const char* glslTypeNameFor(std::string_view canonicalName);

const char* wgslTypeNameFor(std::string_view canonicalName);

const char* hlslTypeNameFor(std::string_view canonicalName);
} // namespace eacp::GPU
