#pragma once

#include "Word.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace eacp::GPU::CpuCompute
{
// An unbound slot has a null data pointer and a count of zero.
struct NativeSlot
{
    std::byte* data = nullptr;
    Word count = 0;
};

// Slots are in the kernel's slot order, uniforms packed a word per scalar in
// member order, extents in threads. Valid only during the call.
struct NativeDispatch
{
    std::span<const NativeSlot> slots;
    std::span<const Word> uniforms;
    std::array<Word, 3> extents {};
    std::array<Word, 3> groupsPerAxis {};
};

// Groups [begin, end), numbered x fastest.
struct NativeGroupRange
{
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
};

// Called from many threads at once, each with a range of its own.
using NativeKernel = void (*)(const NativeDispatch& dispatch,
                              NativeGroupRange groups);
} // namespace eacp::GPU::CpuCompute
