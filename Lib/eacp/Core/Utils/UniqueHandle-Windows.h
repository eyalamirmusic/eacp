#pragma once

#include "WinInclude.h"

namespace eacp::Windows
{
// Owns one kernel HANDLE; null and INVALID_HANDLE_VALUE are both empty.
class UniqueHandle
{
public:
    UniqueHandle() = default;

    explicit UniqueHandle(HANDLE handleToOwn)
        : handle(handleToOwn)
    {
    }

    ~UniqueHandle() { reset(); }

    UniqueHandle(UniqueHandle&& other) noexcept
        : handle(other.release())
    {
    }

    UniqueHandle& operator=(UniqueHandle&& other) noexcept
    {
        reset(other.release());
        return *this;
    }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    static bool isValidHandle(HANDLE handle)
    {
        return handle != nullptr && handle != INVALID_HANDLE_VALUE;
    }

    bool isValid() const { return isValidHandle(handle); }
    explicit operator bool() const { return isValid(); }

    HANDLE get() const { return isValid() ? handle : nullptr; }

    HANDLE release()
    {
        auto released = get();
        handle = nullptr;
        return released;
    }

    void reset(HANDLE handleToOwn = nullptr)
    {
        auto old = handle;
        handle = handleToOwn;

        if (isValidHandle(old) && old != handleToOwn)
            CloseHandle(old);
    }

    // Closes what is held and returns the empty slot, for an out-parameter.
    HANDLE* put()
    {
        reset();
        return &handle;
    }

private:
    HANDLE handle = nullptr;
};
} // namespace eacp::Windows
