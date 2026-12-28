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
} // namespace

NativeFile lockFileOpen(const FilePath& path)
{
    auto fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);

    if (fd < 0)
        throwErrno("cannot open lock file '" + path.str() + "'");

    return fd;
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
