#pragma once

#include "../Common.h"

#include "ShaderTypes.h"

namespace eacp::GPU
{
// MSL struct rules: a vec2 aligns to 8, a vec3, vec4 or matrix to 16, and a
// matrix column takes uniformColumnStride bytes.
int uniformAlignment(ValueType type);

constexpr int uniformColumnStride = 16;

int uniformSlotStride(ValueType type);

// Two-row matrices, which MSL declares as float4 columns.
bool isMetalWidenedUniform(ValueType type);

int uniformPackedSize(ValueType type, bool std140);

int alignUp(int value, int alignment);

Vector<int> uniformOffsets(const Vector<ValueType>& types);

int hlslPackedOffset(int cursor, ValueType type);

int std140PackedOffset(int cursor, ValueType type);

int uniformBlockSize(const Vector<ValueType>& types);

constexpr int std140BlockAlignment = 16;

int std140BlockSize(const Vector<ValueType>& types);
} // namespace eacp::GPU
