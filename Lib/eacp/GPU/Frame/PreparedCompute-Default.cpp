#include "PreparedComputeCapture.h"

namespace eacp::GPU
{
struct PreparedCompute::Native
{
};

bool PreparedCompute::isSupported(const Device&)
{
    return false;
}

Pimpl<PreparedCompute::Native> PreparedCompute::makeEmptyNative()
{
    return {};
}

Pimpl<PreparedCompute::Native> PreparedCompute::makeNative(Device&, const Capture&)
{
    return {};
}

bool PreparedCompute::submitNative(const void*, int)
{
    return false;
}

bool PreparedCompute::isComplete() const
{
    return true;
}

bool PreparedCompute::failed() const
{
    return false;
}

void PreparedCompute::waitNative() {}

Span<std::uint8_t> PreparedCompute::nativeBytes(int) const
{
    return {};
}
} // namespace eacp::GPU
