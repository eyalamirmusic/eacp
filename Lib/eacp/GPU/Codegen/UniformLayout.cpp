#include "UniformLayout.h"

namespace eacp::GPU
{
int uniformAlignment(ValueType type)
{
    if (isMatrix(type))
        return 16;

    switch (type)
    {
        case ValueType::Float:
        case ValueType::UInt:
        case ValueType::Int:
        case ValueType::Bool:
            return 4;
        case ValueType::Float2:
        case ValueType::UInt2:
        case ValueType::Int2:
        case ValueType::Bool2:
            return 8;
        default:
            return 16;
    }
}

int uniformSlotStride(ValueType type)
{
    if (type == ValueType::Float3 || type == ValueType::UInt3
        || type == ValueType::Int3 || type == ValueType::Bool3)
        return 16;

    if (isMatrix(type))
        return matrixColumns(type) * uniformColumnStride;

    return byteSize(type);
}

bool isMetalWidenedUniform(ValueType type)
{
    return isMatrix(type) && matrixRows(type) == 2;
}

int uniformPackedSize(ValueType type, bool std140)
{
    if (!isMatrix(type))
        return byteSize(type);

    auto columns = matrixColumns(type);

    if (std140)
        return columns * uniformColumnStride;

    return (columns - 1) * uniformColumnStride + matrixRows(type) * 4;
}

int alignUp(int value, int alignment)
{
    return (value + alignment - 1) / alignment * alignment;
}

int hlslPackedOffset(int cursor, ValueType type)
{
    if (isMatrix(type))
        return alignUp(cursor, 16);

    auto size = byteSize(type);
    auto crossesRegister = cursor / 16 != (cursor + size - 1) / 16;
    return crossesRegister ? alignUp(cursor, 16) : cursor;
}

int std140PackedOffset(int cursor, ValueType type)
{
    return alignUp(cursor, uniformAlignment(type));
}

Vector<int> uniformOffsets(const Vector<ValueType>& types)
{
    auto offsets = Vector<int> {};
    auto cursor = 0;

    for (auto type: types)
    {
        auto offset = alignUp(cursor, uniformAlignment(type));
        offsets.add(offset);
        cursor = offset + uniformSlotStride(type);
    }

    return offsets;
}

int uniformBlockSize(const Vector<ValueType>& types)
{
    auto cursor = 0;
    auto blockAlignment = 1;

    for (auto type: types)
    {
        cursor = alignUp(cursor, uniformAlignment(type)) + uniformSlotStride(type);

        if (uniformAlignment(type) > blockAlignment)
            blockAlignment = uniformAlignment(type);
    }

    return alignUp(cursor, blockAlignment);
}

int std140BlockSize(const Vector<ValueType>& types)
{
    return alignUp(uniformBlockSize(types), std140BlockAlignment);
}
} // namespace eacp::GPU
