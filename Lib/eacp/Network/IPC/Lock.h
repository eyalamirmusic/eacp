#pragma once

#include "../Common.h"

#include <stdexcept>

namespace eacp::IPC
{

struct Error : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

// Shared by this user's processes and threads; not recursive. Hold it with
// ScopedLock. The kernel releases it when the holder exits or crashes.
class Lock
{
public:
    // Throws IPC::Error when name cannot be backed by a file. Names that differ
    // only in characters a filename cannot carry collide.
    explicit Lock(std::string_view name);

    ~Lock();

    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    Lock(Lock&&) = delete;
    Lock& operator=(Lock&&) = delete;

private:
    friend class ScopedLock;

    bool tryAcquire();
    bool tryAcquire(Time::MS timeout);
    void release();

    struct Impl;
    OwningPointer<Impl> impl;
};

// Never blocks indefinitely and may lose: check isLocked() before the critical
// section.
class ScopedLock
{
public:
    explicit ScopedLock(Lock& lockToUse);

    // Polls until timeout elapses.
    ScopedLock(Lock& lockToUse, Time::MS timeout);

    ~ScopedLock();

    ScopedLock(const ScopedLock&) = delete;
    ScopedLock& operator=(const ScopedLock&) = delete;
    ScopedLock(ScopedLock&&) = delete;
    ScopedLock& operator=(ScopedLock&&) = delete;

    [[nodiscard]] bool isLocked() const;
    explicit operator bool() const;

private:
    Lock& lock;
    bool locked = false;
};

} // namespace eacp::IPC
