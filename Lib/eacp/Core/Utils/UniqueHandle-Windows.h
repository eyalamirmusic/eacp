#pragma once

#include "WinInclude.h"

namespace eacp::Windows
{
// Owns one kernel HANDLE and closes it with CloseHandle. Win32 reports a
// missing handle as null from most calls and as INVALID_HANDLE_VALUE from
// CreateFileW, CreateToolhelp32Snapshot and a few others, so both are empty.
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

    // For an out-parameter (CreatePipe, DuplicateHandle): closes what is held
    // and hands the call the empty slot to fill.
    HANDLE* put()
    {
        reset();
        return &handle;
    }

private:
    HANDLE handle = nullptr;
};
} // namespace eacp::Windows
