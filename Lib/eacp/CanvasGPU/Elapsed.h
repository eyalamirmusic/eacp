#pragma once

#include <eacp/Core/Utils/Time.h>

namespace eacp::CanvasGPU
{
inline double secondsSince(const Time::Instant& started)
{
    return (Time::Instant::now() - started).seconds();
}
} // namespace eacp::CanvasGPU
