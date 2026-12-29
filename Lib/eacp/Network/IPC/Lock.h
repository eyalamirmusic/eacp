#pragma once

#include "../Common.h"

#include <eacp/Core/Utils/FilePath.h>

#include <stdexcept>

namespace eacp::IPC
{

struct Error : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

struct MissingFileError : Error
{
    using Error::Error;
};

enum class IfMissing
{
    Create,
    Throw
};

// Any number of Shared holders or one Exclusive. Not fair: overlapping Shared
// holders can keep an Exclusive one waiting indefinitely.
enum class LockMode
{
    Exclusive,
    Shared
};

// Spans processes and threads; not recursive, no upgrade between modes. Hold it
// with ScopedLock. The kernel releases it when the holder exits or crashes.
class Lock
{
public:
    // Spans this user's processes. Throws IPC::Error when name cannot be backed
    // by a file. Names that differ only in characters a filename cannot carry
    // collide.
    explicit Lock(std::string_view name);

    // Spans every process that can read the file. IfMissing::Throw reports an
    // absent file as MissingFileError; any other failure is an IPC::Error.
    Lock(const FilePath& path, IfMissing ifMissing);

    ~Lock();

    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    Lock(Lock&&) = delete;
    Lock& operator=(Lock&&) = delete;

private:
    friend class ScopedLock;

    bool tryAcquire(LockMode mode);
    bool tryAcquire(Time::MS timeout, LockMode mode);
    void release();

    struct Impl;
    OwningPointer<Impl> impl;
};

// Never blocks indefinitely and may lose: check isLocked() before the critical
// section.
class ScopedLock
{
public:
    explicit ScopedLock(Lock& lockToUse, LockMode mode = LockMode::Exclusive);

    // Polls until timeout elapses.
    ScopedLock(Lock& lockToUse,
               Time::MS timeout,
               LockMode mode = LockMode::Exclusive);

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
