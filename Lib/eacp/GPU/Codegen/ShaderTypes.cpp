#include "ShaderTypes.h"

namespace eacp::GPU
{
int matrixOrder(ValueType type)
{
    return matrixColumns(type) == matrixRows(type) ? matrixColumns(type) : 0;
}

ValueType floatVectorOf(int width)
{
    switch (width)
    {
        case 2:
            return ValueType::Float2;
        case 3:
            return ValueType::Float3;
        case 4:
            return ValueType::Float4;
        default:
            return ValueType::Float;
    }
}

ValueType halfVectorOf(int width)
{
    switch (width)
    {
        case 2:
            return ValueType::Half2;
        case 3:
            return ValueType::Half3;
        case 4:
            return ValueType::Half4;
        default:
            return ValueType::Half;
    }
}

ValueType matrixOf(int columns, int rows, bool half)
{
    constexpr ValueType shapes[3][3] = {
        {ValueType::Float2x2, ValueType::Float2x3, ValueType::Float2x4},
        {ValueType::Float3x2, ValueType::Float3x3, ValueType::Float3x4},
        {ValueType::Float4x2, ValueType::Float4x3, ValueType::Float4x4}};

    constexpr ValueType halfShapes[3][3] = {
        {ValueType::Half2x2, ValueType::Half2x3, ValueType::Half2x4},
        {ValueType::Half3x2, ValueType::Half3x3, ValueType::Half3x4},
        {ValueType::Half4x2, ValueType::Half4x3, ValueType::Half4x4}};

    return half ? halfShapes[columns - 2][rows - 2] : shapes[columns - 2][rows - 2];
}

ValueType transposedMatrix(ValueType type)
{
    return matrixOf(matrixRows(type), matrixColumns(type), isHalf(type));
}

ValueType matrixColumnType(ValueType type)
{
    return isHalf(type) ? halfVectorOf(matrixRows(type))
                        : floatVectorOf(matrixRows(type));
}

ValueType halfEquivalent(ValueType type)
{
    if (isMatrix(type))
        return matrixOf(matrixColumns(type), matrixRows(type), true);

    switch (type)
    {
        case ValueType::Float:
        case ValueType::Float2:
        case ValueType::Float3:
        case ValueType::Float4:
            return halfVectorOf(componentCount(type));
        default:
            return type;
    }
}

ValueType floatEquivalent(ValueType type)
{
    if (!isHalf(type))
        return type;

    if (isMatrix(type))
        return matrixOf(matrixColumns(type), matrixRows(type));

    return floatVectorOf(componentCount(type));
}

int byteSize(ValueType type)
{
    return componentCount(type) * (isHalf(type) ? 2 : 4);
}

int storageComponentOffset(ValueType type, int component)
{
    auto scalar = storageScalarBytes(type);

    if (!isMatrix(type))
        return component * scalar;

    auto rows = matrixRows(type);
    return component / rows * storageColumnStride(type) + component % rows * scalar;
}

const char* typeName(ValueType type)
{
    switch (type)
    {
        case ValueType::Float:
            return "float";
        case ValueType::Float2:
            return "float2";
        case ValueType::Float3:
            return "float3";
        case ValueType::Float4:
            return "float4";
        case ValueType::Float2x2:
            return "float2x2";
        case ValueType::Float3x3:
            return "float3x3";
        case ValueType::Float4x4:
            return "float4x4";
        case ValueType::Float2x3:
            return "float2x3";
        case ValueType::Float2x4:
            return "float2x4";
        case ValueType::Float3x2:
            return "float3x2";
        case ValueType::Float3x4:
            return "float3x4";
        case ValueType::Float4x2:
            return "float4x2";
        case ValueType::Float4x3:
            return "float4x3";
        case ValueType::UInt:
            return "uint";
        case ValueType::UInt2:
            return "uint2";
        case ValueType::UInt3:
            return "uint3";
        case ValueType::UInt4:
            return "uint4";
        case ValueType::Int:
            return "int";
        case ValueType::Int2:
            return "int2";
        case ValueType::Int3:
            return "int3";
        case ValueType::Int4:
            return "int4";
        case ValueType::Bool:
            return "bool";
        case ValueType::Bool2:
            return "bool2";
        case ValueType::Bool3:
            return "bool3";
        case ValueType::Bool4:
            return "bool4";
        case ValueType::Half:
            return "half";
        case ValueType::Half2:
            return "half2";
        case ValueType::Half3:
            return "half3";
        case ValueType::Half4:
            return "half4";
        case ValueType::Half2x2:
            return "half2x2";
        case ValueType::Half3x3:
            return "half3x3";
        case ValueType::Half4x4:
            return "half4x4";
        case ValueType::Half2x3:
            return "half2x3";
        case ValueType::Half2x4:
            return "half2x4";
        case ValueType::Half3x2:
            return "half3x2";
        case ValueType::Half3x4:
            return "half3x4";
        case ValueType::Half4x2:
            return "half4x2";
        case ValueType::Half4x3:
            return "half4x3";
        case ValueType::Struct:
            return "struct";
    }

    return "float";
}

const char* glslTypeName(ValueType type)
{
    switch (type)
    {
        case ValueType::Float:
            return "float";
        case ValueType::Float2:
            return "vec2";
        case ValueType::Float3:
            return "vec3";
        case ValueType::Float4:
            return "vec4";
        case ValueType::Float2x2:
            return "mat2";
        case ValueType::Float3x3:
            return "mat3";
        case ValueType::Float4x4:
            return "mat4";
        case ValueType::Float2x3:
            return "mat2x3";
        case ValueType::Float2x4:
            return "mat2x4";
        case ValueType::Float3x2:
            return "mat3x2";
        case ValueType::Float3x4:
            return "mat3x4";
        case ValueType::Float4x2:
            return "mat4x2";
        case ValueType::Float4x3:
            return "mat4x3";
        case ValueType::UInt:
            return "uint";
        case ValueType::UInt2:
            return "uvec2";
        case ValueType::UInt3:
            return "uvec3";
        case ValueType::UInt4:
            return "uvec4";
        case ValueType::Int:
            return "int";
        case ValueType::Int2:
            return "ivec2";
        case ValueType::Int3:
            return "ivec3";
        case ValueType::Int4:
            return "ivec4";
        case ValueType::Bool:
            return "bool";
        case ValueType::Bool2:
            return "bvec2";
        case ValueType::Bool3:
            return "bvec3";
        case ValueType::Bool4:
            return "bvec4";
        case ValueType::Half:
            return "float16_t";
        case ValueType::Half2:
            return "f16vec2";
        case ValueType::Half3:
            return "f16vec3";
        case ValueType::Half4:
            return "f16vec4";
        case ValueType::Half2x2:
            return "f16mat2";
        case ValueType::Half3x3:
            return "f16mat3";
        case ValueType::Half4x4:
            return "f16mat4";
        case ValueType::Half2x3:
            return "f16mat2x3";
        case ValueType::Half2x4:
            return "f16mat2x4";
        case ValueType::Half3x2:
            return "f16mat3x2";
        case ValueType::Half3x4:
            return "f16mat3x4";
        case ValueType::Half4x2:
            return "f16mat4x2";
        case ValueType::Half4x3:
            return "f16mat4x3";
        case ValueType::Struct:
            return "struct";
    }

    return "float";
}

const char* hlslTypeName(ValueType type)
{
    auto held = floatEquivalent(type);
    return isMatrix(held) ? typeName(transposedMatrix(held)) : typeName(held);
}

const char* glslTypeNameFor(std::string_view canonicalName)
{
    for (auto raw = 0; raw <= static_cast<int>(lastValueType); ++raw)
    {
        auto type = static_cast<ValueType>(raw);

        if (canonicalName == typeName(type))
            return glslTypeName(type);
    }

    return nullptr;
}

const char* hlslTypeNameFor(std::string_view canonicalName)
{
    for (auto raw = static_cast<int>(ValueType::Half);
         raw <= static_cast<int>(lastValueType);
         ++raw)
    {
        auto type = static_cast<ValueType>(raw);

        if (canonicalName == typeName(type))
            return hlslTypeName(type);
    }

    return nullptr;
}
} // namespace eacp::GPU
