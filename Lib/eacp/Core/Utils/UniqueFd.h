#pragma once

#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#include <utility>

namespace eacp::Posix
{
// Owns one file descriptor and closes it. Every negative value is empty.
class UniqueFd
{
public:
    UniqueFd() = default;

    explicit UniqueFd(int fdToOwn)
        : fd(fdToOwn < 0 ? -1 : fdToOwn)
    {
    }

    ~UniqueFd() { reset(); }

    UniqueFd(UniqueFd&& other) noexcept
        : fd(other.release())
    {
    }

    UniqueFd& operator=(UniqueFd&& other) noexcept
    {
        reset(other.release());
        return *this;
    }

    UniqueFd(const UniqueFd&) = delete;
    UniqueFd& operator=(const UniqueFd&) = delete;

    bool isValid() const { return fd >= 0; }
    explicit operator bool() const { return isValid(); }

    int get() const { return fd; }

    int release() { return std::exchange(fd, -1); }

    void reset(int fdToOwn = -1)
    {
        auto old = std::exchange(fd, fdToOwn < 0 ? -1 : fdToOwn);

        if (old >= 0 && old != fd)
            ::close(old);
    }

private:
    int fd = -1;
};

struct FdPipe
{
    bool isValid() const { return readEnd.isValid() && writeEnd.isValid(); }

    UniqueFd readEnd;
    UniqueFd writeEnd;
};

// Close-on-exec, so a child spawned meanwhile by another thread never inherits
// either end; dup2 onto a child's stdio clears the flag on the copy. Both ends
// are empty, with errno set, when the pipe could not be made. Apple has no
// pipe2, so there the flag is set in a second call.
inline FdPipe openCloseOnExecPipe()
{
    int ends[2] = {-1, -1};

#if defined(__APPLE__)
    if (::pipe(ends) != 0)
        return {};

    ::fcntl(ends[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(ends[1], F_SETFD, FD_CLOEXEC);
#else
    if (::pipe2(ends, O_CLOEXEC) != 0)
        return {};
#endif

    return {UniqueFd {ends[0]}, UniqueFd {ends[1]}};
}

// Calls `call` again for as long as it fails with EINTR, and returns its first
// other result.
template <typename Fn>
auto retryOnEintr(Fn&& call)
{
    for (;;)
    {
        auto result = call();

        if (result >= 0 || errno != EINTR)
            return result;
    }
}
} // namespace eacp::Posix
