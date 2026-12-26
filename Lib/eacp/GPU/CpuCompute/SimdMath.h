#pragma once

#include "Word.h"

namespace eacp::GPU::CpuCompute::SimdMath
{
// Rows of float bits. A lane's result depends on its input alone, never on its
// position or on the count. `out` may equal an input, but not overlap it otherwise.
void sin(Word* out, const Word* in, int count);
void cos(Word* out, const Word* in, int count);
void tan(Word* out, const Word* in, int count);
void atan(Word* out, const Word* in, int count);
void tanh(Word* out, const Word* in, int count);
void exp(Word* out, const Word* in, int count);
void exp2(Word* out, const Word* in, int count);
void log(Word* out, const Word* in, int count);
void log2(Word* out, const Word* in, int count);
void log10(Word* out, const Word* in, int count);
void pow(Word* out, const Word* base, const Word* exponent, int count);
void atan2(Word* out, const Word* y, const Word* x, int count);

// Lanes::minimum and Lanes::maximum, bit for bit, except that on ARM a signalling
// NaN gives a quiet NaN.
void minimum(Word* out, const Word* a, const Word* b, int count);
void maximum(Word* out, const Word* a, const Word* b, int count);
void clamp(Word* out, const Word* x, const Word* low, const Word* high, int count);

// Detects the CPU, which may lock the first time. Call before a realtime thread
// evaluates a row; constructing a Plan does.
void selectKernels();
} // namespace eacp::GPU::CpuCompute::SimdMath
