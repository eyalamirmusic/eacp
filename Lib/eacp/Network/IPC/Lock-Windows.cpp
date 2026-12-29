#include "LockInternal.h"

#include <eacp/Core/Utils/WinInclude.h>

namespace eacp::IPC::detail
{
namespace
{
[[noreturn]] void throwLastError(const std::string& context)
{
    throw Error(context + ": Windows error " + std::to_string(::GetLastError()));
}

bool lastErrorIsMissingFile()
{
    auto error = ::GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

NativeFile openFile(const FilePath& path, DWORD access, DWORD disposition)
{
    auto handle = ::CreateFileW(path.wide().c_str(),
                                access,
                                FILE_SHARE_READ | FILE_SHARE_WRITE,
                                nullptr,
                                disposition,
                                FILE_ATTRIBUTE_NORMAL,
                                nullptr);

    if (handle != INVALID_HANDLE_VALUE)
        return (NativeFile) (std::intptr_t) handle;

    if (disposition == OPEN_EXISTING && lastErrorIsMissingFile())
        throw MissingFileError("no lock file at '" + path.str() + "'");

    throwLastError("cannot open lock file '" + path.str() + "'");
}
} // namespace

NativeFile lockFileOpen(const FilePath& path)
{
    return openFile(path, GENERIC_READ | GENERIC_WRITE, OPEN_ALWAYS);
}

NativeFile lockFileOpenShareable(const FilePath& path, IfMissing ifMissing)
{
    auto disposition = ifMissing == IfMissing::Create ? OPEN_ALWAYS : OPEN_EXISTING;
    return openFile(path, GENERIC_READ, disposition);
}

bool lockFileTryLock(NativeFile file, LockMode mode)
{
    auto overlapped = OVERLAPPED {};
    auto flags = DWORD {LOCKFILE_FAIL_IMMEDIATELY};

    if (mode == LockMode::Exclusive)
        flags |= LOCKFILE_EXCLUSIVE_LOCK;

    if (::LockFileEx((HANDLE) file, flags, 0, MAXDWORD, MAXDWORD, &overlapped))
        return true;

    if (::GetLastError() == ERROR_LOCK_VIOLATION)
        return false;

    throwLastError("cannot take lock");
}

void lockFileUnlock(NativeFile file) noexcept
{
    if (file != invalidFile)
    {
        auto overlapped = OVERLAPPED {};
        ::UnlockFileEx((HANDLE) file, 0, MAXDWORD, MAXDWORD, &overlapped);
    }
}

void lockFileClose(NativeFile file) noexcept
{
    if (file != invalidFile)
        ::CloseHandle((HANDLE) file);
}

} // namespace eacp::IPC::detail
