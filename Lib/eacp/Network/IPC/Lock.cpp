#include "LockInternal.h"
#include "Names.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/StdPath.h>

#include <system_error>

namespace eacp::IPC
{
namespace
{
constexpr auto pollInterval = Time::MS {25};

FilePath lockDirectory()
{
    auto appData = FilePath::appDataDirectory();

    if (appData.empty())
        throw Error("cannot resolve the app data directory");

    auto directory = appData / "eacp" / "Locks";
    auto failure = std::error_code {};
    std::filesystem::create_directories(toStdPath(directory), failure);

    if (failure)
        throw Error("cannot create '" + directory.str() + "': " + failure.message());

    return directory;
}

FilePath lockFilePath(std::string_view name)
{
    if (name.empty())
        throw Error("lock name is empty");

    return lockDirectory() / (detail::foldToFileName(name) + ".lock");
}
} // namespace

struct Lock::Impl
{
    ~Impl() { detail::lockFileClose(file); }

    Threads::Mutex mutex;
    detail::NativeFile file = detail::invalidFile;
    LockMode heldMode = LockMode::Exclusive;
    int holders = 0;
};

Lock::Lock(std::string_view name)
{
    impl.create();
    impl->file = detail::lockFileOpen(lockFilePath(name));
}

Lock::Lock(const FilePath& path, IfMissing ifMissing)
{
    impl.create();
    impl->file = detail::lockFileOpenShareable(path, ifMissing);
}

Lock::~Lock() = default;

bool Lock::tryAcquire(LockMode mode)
{
    auto guard = Threads::ScopedLock {impl->mutex};

    if (impl->holders > 0)
    {
        auto bothShared =
            mode == LockMode::Shared && impl->heldMode == LockMode::Shared;

        if (bothShared)
            ++impl->holders;

        return bothShared;
    }

    if (!detail::lockFileTryLock(impl->file, mode))
        return false;

    impl->heldMode = mode;
    impl->holders = 1;
    return true;
}

bool Lock::tryAcquire(Time::MS timeout, LockMode mode)
{
    auto deadline = Time::Deadline {timeout};

    for (;;)
    {
        if (tryAcquire(mode))
            return true;

        if (deadline.expired())
            return false;

        auto remaining = deadline.remaining();
        Time::sleep(remaining < pollInterval ? remaining : pollInterval);
    }
}

void Lock::release()
{
    auto guard = Threads::ScopedLock {impl->mutex};

    if (impl->holders == 0)
        return;

    if (--impl->holders == 0)
        detail::lockFileUnlock(impl->file);
}

ScopedLock::ScopedLock(Lock& lockToUse, LockMode mode)
    : lock(lockToUse)
{
    locked = lock.tryAcquire(mode);
}

ScopedLock::ScopedLock(Lock& lockToUse, Time::MS timeout, LockMode mode)
    : lock(lockToUse)
{
    locked = lock.tryAcquire(timeout, mode);
}

ScopedLock::~ScopedLock()
{
    if (locked)
        lock.release();
}

bool ScopedLock::isLocked() const
{
    return locked;
}

ScopedLock::operator bool() const
{
    return locked;
}

} // namespace eacp::IPC
