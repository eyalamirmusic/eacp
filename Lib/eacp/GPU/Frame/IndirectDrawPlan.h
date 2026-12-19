#pragma once

#include "../Buffer/Buffer.h"

#include <cstdint>
#include <optional>

namespace eacp::GPU
{
// stride is never zero here.
struct IndirectDrawPlan
{
    std::int64_t offset = 0;
    int drawCount = 0;
    std::int64_t stride = 0;
};

// A stride of zero means tightly packed. Empty without a trace when drawCount is
// below one; any other refusal is traced.
std::optional<IndirectDrawPlan> planIndirectDraws(const Buffer& arguments,
                                                  std::int64_t offset,
                                                  int drawCount,
                                                  std::int64_t stride,
                                                  std::int64_t recordBytes);

bool isValidDrawCountBuffer(const Buffer& count, std::int64_t countOffset);

void traceIndirectCountUnsupported();
} // namespace eacp::GPU
