#pragma once

namespace eacp
{
// Drains Apple's autoreleased objects at the end of the scope; a no-op
// elsewhere.
class ScopedAutoReleasePool
{
public:
    ScopedAutoReleasePool();
    ~ScopedAutoReleasePool();

    ScopedAutoReleasePool(const ScopedAutoReleasePool&) = delete;
    ScopedAutoReleasePool& operator=(const ScopedAutoReleasePool&) = delete;

private:
    [[maybe_unused]] void* pool = nullptr;
};
} // namespace eacp
