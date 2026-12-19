#pragma once

#include <cstdint>

namespace eacp::GPU
{
struct DrawArguments
{
    std::uint32_t vertexCount = 0;
    std::uint32_t instanceCount = 1;
    std::uint32_t firstVertex = 0;
    std::uint32_t firstInstance = 0;
};

// firstIndex counts from the start of the bound index range.
struct DrawIndexedArguments
{
    std::uint32_t indexCount = 0;
    std::uint32_t instanceCount = 1;
    std::uint32_t firstIndex = 0;
    std::int32_t baseVertex = 0;
    std::uint32_t firstInstance = 0;
};

static_assert(sizeof(DrawArguments) == 16);
static_assert(sizeof(DrawIndexedArguments) == 20);
} // namespace eacp::GPU
