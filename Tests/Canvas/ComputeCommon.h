#pragma once

#include <eacp/CanvasGPU/ComputeCanvas.h>

#include <cstdio>
#include <cstdlib>
#include <string>

namespace CanvasComputeCommon
{
// Prints the GPU adapter before anything draws on it; when
// EACP_CANVAS_REQUIRE_ADAPTER names an adapter, aborts on any other.
inline void requireAdapter()
{
    static const auto checked = []
    {
        auto name = eacp::CanvasGPU::ComputeCanvas::deviceName();
        std::fprintf(stderr, "adapter %s\n", name.c_str());
        std::fflush(stderr);

        if (auto required = std::getenv("EACP_CANVAS_REQUIRE_ADAPTER");
            required && name != required)
        {
            std::fprintf(stderr, "adapter is not %s: aborting\n", required);
            std::fflush(stderr);
            std::abort();
        }

        return true;
    }();

    (void) checked;
}
} // namespace CanvasComputeCommon
