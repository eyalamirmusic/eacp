#include "LockInternal.h"

#include <eacp/Core/Utils/UniqueFd.h>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

namespace eacp::IPC::detail
{
namespace
{
[[noreturn]] void throwErrno(const std::string& context)
{
    throw Error(context + ": " + std::strerror(errno));
}

NativeFile openFile(const FilePath& path, int flags, mode_t permissions)
{
    auto fd = ::open(path.c_str(), flags | O_CLOEXEC, permissions);

    if (fd >= 0)
        return fd;

    if (errno == ENOENT && (flags & O_CREAT) == 0)
        throw MissingFileError("no lock file at '" + path.str() + "'");

    throwErrno("cannot open lock file '" + path.str() + "'");
}
} // namespace

NativeFile lockFileOpen(const FilePath& path)
{
    return openFile(path, O_RDWR | O_CREAT, 0600);
}

NativeFile lockFileOpenShareable(const FilePath& path, IfMissing ifMissing)
{
    auto creation = ifMissing == IfMissing::Create ? O_CREAT : 0;
    return openFile(path, O_RDONLY | creation, 0666);
}

bool lockFileTryLock(NativeFile file, LockMode mode)
{
    auto operation = mode == LockMode::Shared ? LOCK_SH : LOCK_EX;

    while (::flock((int) file, operation | LOCK_NB) != 0)
    {
        if (Posix::wouldBlock(errno))
            return false;

        if (errno != EINTR)
            throwErrno("cannot take lock");
    }

    return true;
}

void lockFileUnlock(NativeFile file) noexcept
{
    if (file != invalidFile)
        ::flock((int) file, LOCK_UN);
}

void lockFileClose(NativeFile file) noexcept
{
    if (file != invalidFile)
        ::close((int) file);
}

} // namespace eacp::IPC::detail
