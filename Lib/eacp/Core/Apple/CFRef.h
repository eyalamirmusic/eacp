#pragma once

#include <CoreFoundation/CoreFoundation.h>

namespace eacp
{
template <typename T>
class CFRef
{
public:
    CFRef() = default;
    CFRef(T ref) noexcept
        : ref(ref)
    {
    }

    ~CFRef() { release(); }

    // A second owner needs an explicit CFRetain.
    CFRef(const CFRef&) = delete;
    CFRef& operator=(const CFRef&) = delete;

    CFRef(CFRef&& other) noexcept
        : ref(other.ref)
    {
        other.ref = nullptr;
    }

    CFRef& operator=(CFRef&& other) noexcept
    {
        if (this != &other)
        {
            release();
            ref = other.ref;
            other.ref = nullptr;
        }

        return *this;
    }

    void release() noexcept
    {
        if (ref)
            CFRelease(ref);

        ref = nullptr;
    }

    void reset(T other) noexcept
    {
        release();
        ref = other;
    }

    T get() const noexcept { return ref; }
    operator T() const noexcept { return ref; }
    explicit operator bool() const noexcept { return ref != nullptr; }

private:
    T ref = nullptr;
};

} // namespace eacp
