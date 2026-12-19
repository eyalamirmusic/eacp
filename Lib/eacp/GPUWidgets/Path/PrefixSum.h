#pragma once

#include "../Common.h"

#include <eacp/GPU/Buffer/Buffer.h>

#include <optional>

namespace eacp::GPU
{
class ComputePass;
}

namespace eacp::GPUWidgets
{
// An exclusive prefix sum over a GPU buffer of unsigned integers.
class PrefixSum
{
public:
    PrefixSum() = default;

    // Writes the sums of counts[0, count) into offsets and leaves counts zeroed.
    // Both buffers must hold at least count unsigned integers.
    void run(GPU::ComputePass& pass,
             const GPU::Buffer& counts,
             const GPU::Buffer& offsets,
             int count);

    constexpr int getDispatchCount() const { return dispatches; }

private:
    struct Level
    {
        int count = 0;
        int groups = 0;
        std::optional<GPU::Buffer> totals;
        std::optional<GPU::Buffer> offsets;
    };

    static constexpr int maxLevels = 4;

    Array<Level, maxLevels> levels;
    int levelCount = 0;
    int dispatches = 0;
};
} // namespace eacp::GPUWidgets
