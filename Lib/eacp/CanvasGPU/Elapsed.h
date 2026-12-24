#pragma once

#include <chrono>

namespace eacp::CanvasGPU
{
inline double secondsSince(std::chrono::steady_clock::time_point started)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - started)
        .count();
}
} // namespace eacp::CanvasGPU
