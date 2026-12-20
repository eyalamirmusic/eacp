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

// Both ends close-on-exec; both empty, with errno set, on failure.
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

// Sets or clears O_NONBLOCK, keeping the other status flags; false on failure.
inline bool setNonBlocking(int fd, bool enabled = true)
{
    auto flags = ::fcntl(fd, F_GETFL, 0);

    if (flags < 0)
        return false;

    auto wanted = enabled ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
    return ::fcntl(fd, F_SETFL, wanted) == 0;
}

inline bool wouldBlock(int error)
{
    return error == EAGAIN || error == EWOULDBLOCK;
}

// A self-pipe, both ends non-blocking and close-on-exec: signal() leaves
// readFd() readable until drain(). Any thread may signal.
class WakePipe
{
public:
    WakePipe()
        : ends(openCloseOnExecPipe())
    {
        if (!ends.isValid())
            return;

        setNonBlocking(ends.readEnd.get());
        setNonBlocking(ends.writeEnd.get());
    }

    bool isValid() const { return ends.isValid(); }

    int readFd() const { return ends.readEnd.get(); }

    void signal() const
    {
        if (!ends.writeEnd)
            return;

        auto byte = char {1};
        auto written = ::write(ends.writeEnd.get(), &byte, 1);
        (void) written;
    }

    void drain() const
    {
        if (!ends.readEnd)
            return;

        char scratch[64];

        while (::read(ends.readEnd.get(), scratch, sizeof(scratch)) > 0)
        {
        }
    }

private:
    FdPipe ends;
};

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
