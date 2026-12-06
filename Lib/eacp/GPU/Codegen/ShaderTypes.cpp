#include "ShaderTypes.h"

namespace eacp::GPU
{
namespace
{
constexpr ValueType findValueType(ValueFamily family, int columns, int rows)
{
    for (const auto& traits: valueTypeTable)
        if (traits.family == family && traits.columns == columns
            && traits.rows == rows)
            return traits.type;

    return ValueType::Struct;
}

constexpr ValueType vectorOf(ValueFamily family, int width)
{
    return findValueType(family, 1, width >= 2 && width <= 4 ? width : 1);
}

constexpr ValueType sameShapeIn(ValueFamily family, ValueType type)
{
    const auto& traits = getValueTypeTraits(type);
    return findValueType(family, traits.columns, traits.rows);
}

const char* findSpellingOfName(std::string_view canonicalName,
                               ValueType first,
                               const char* ValueTypeTraits::* spelling)
{
    for (auto raw = static_cast<int>(first); raw <= static_cast<int>(lastValueType);
         ++raw)
    {
        const auto& traits = getValueTypeTraits(static_cast<ValueType>(raw));

        if (canonicalName == traits.name)
            return traits.*spelling;
    }

    return nullptr;
}
} // namespace

int matrixOrder(ValueType type)
{
    return matrixColumns(type) == matrixRows(type) ? matrixColumns(type) : 0;
}

ValueType floatVectorOf(int width)
{
    return vectorOf(ValueFamily::Float, width);
}

ValueType halfVectorOf(int width)
{
    return vectorOf(ValueFamily::Half, width);
}

ValueType matrixOf(int columns, int rows, bool half)
{
    return findValueType(
        half ? ValueFamily::Half : ValueFamily::Float, columns, rows);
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
    if (getValueFamily(type) != ValueFamily::Float)
        return type;

    return sameShapeIn(ValueFamily::Half, type);
}

ValueType floatEquivalent(ValueType type)
{
    if (!isHalf(type))
        return type;

    return sameShapeIn(ValueFamily::Float, type);
}

int byteSize(ValueType type)
{
    return componentCount(type) * storageScalarBytes(type);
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
    return getValueTypeTraits(type).name;
}

const char* glslTypeName(ValueType type)
{
    return getValueTypeTraits(type).glslName;
}

const char* hlslTypeName(ValueType type)
{
    return getValueTypeTraits(type).hlslName;
}

const char* wgslTypeName(ValueType type)
{
    return getValueTypeTraits(type).wgslName;
}

const char* glslTypeNameFor(std::string_view canonicalName)
{
    return findSpellingOfName(
        canonicalName, ValueType::Float, &ValueTypeTraits::glslName);
}

const char* hlslTypeNameFor(std::string_view canonicalName)
{
    return findSpellingOfName(
        canonicalName, ValueType::Half, &ValueTypeTraits::hlslName);
}

const char* wgslTypeNameFor(std::string_view canonicalName)
{
    return findSpellingOfName(
        canonicalName, ValueType::Float, &ValueTypeTraits::wgslName);
}
} // namespace eacp::GPU
