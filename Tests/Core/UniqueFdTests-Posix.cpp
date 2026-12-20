// Posix::UniqueFd, observed through a pipe: a non-blocking read end reports
// end-of-file exactly when every descriptor on the write end has been closed.

#include "Common.h"
#include <eacp/Core/Utils/UniqueFd.h>

#include <poll.h>
#include <utility>

using namespace nano;
using eacp::Posix::FdPipe;
using eacp::Posix::UniqueFd;

namespace UniqueFdTests
{
namespace
{
FdPipe openPipe()
{
    auto pipe = eacp::Posix::openCloseOnExecPipe();
    eacp::Posix::setNonBlocking(pipe.readEnd.get());
    return pipe;
}

bool isNonBlocking(int fd)
{
    return (::fcntl(fd, F_GETFL, 0) & O_NONBLOCK) != 0;
}

bool isReadable(int fd)
{
    auto waiting = pollfd {fd, POLLIN, 0};
    return ::poll(&waiting, 1, 0) == 1 && (waiting.revents & POLLIN) != 0;
}

bool writeEndClosed(const FdPipe& pipe)
{
    auto byte = char {};
    return ::read(pipe.readEnd.get(), &byte, 1) == 0;
}

bool isOpenDescriptor(int fd)
{
    return ::fcntl(fd, F_GETFD) != -1;
}
} // namespace

auto tNegativeIsEmpty = test("UniqueFd/negativeIsEmpty") = []
{
    auto none = UniqueFd {};
    auto negative = UniqueFd {-5};

    check(!none && !none.isValid() && none.get() == -1);
    check(!negative && negative.get() == -1);
    check(negative.release() == -1);
};

auto tPipeIsCloseOnExec = test("UniqueFd/pipeIsCloseOnExec") = []
{
    auto pipe = openPipe();

    check(pipe.isValid());

    for (auto fd: {pipe.readEnd.get(), pipe.writeEnd.get()})
        check((::fcntl(fd, F_GETFD) & FD_CLOEXEC) != 0);

    check(!writeEndClosed(pipe));
};

auto tResetCloses = test("UniqueFd/resetCloses") = []
{
    auto pipe = openPipe();
    const auto writeFd = pipe.writeEnd.get();

    pipe.writeEnd.reset();

    check(!pipe.writeEnd);
    check(!isOpenDescriptor(writeFd));
    check(writeEndClosed(pipe));
};

auto tDestructionCloses = test("UniqueFd/destructionCloses") = []
{
    auto pipe = openPipe();

    {
        auto owner = std::move(pipe.writeEnd);
        check(!pipe.writeEnd && owner.isValid());
        check(!writeEndClosed(pipe));
    }

    check(writeEndClosed(pipe));
};

auto tMoveAssignClosesWhatWasHeld = test("UniqueFd/moveAssignClosesWhatWasHeld") = []
{
    auto first = openPipe();
    auto second = openPipe();
    const auto secondWrite = second.writeEnd.get();

    first.writeEnd = std::move(second.writeEnd);

    check(writeEndClosed(first));
    check(!writeEndClosed(second));
    check(first.writeEnd.get() == secondWrite);
    check(!second.writeEnd);
};

auto tReleaseGivesUpOwnership = test("UniqueFd/releaseGivesUpOwnership") = []
{
    auto pipe = openPipe();
    auto raw = -1;

    {
        auto owner = std::move(pipe.writeEnd);
        raw = owner.release();
        check(!owner && raw >= 0);
    }

    check(!writeEndClosed(pipe));

    UniqueFd {raw}.reset();
    check(writeEndClosed(pipe));
};

auto tResetToTheSameFdKeepsIt = test("UniqueFd/resetToTheSameFdKeepsIt") = []
{
    auto pipe = openPipe();

    pipe.writeEnd.reset(pipe.writeEnd.get());

    check(pipe.writeEnd.isValid());
    check(!writeEndClosed(pipe));
};

auto tRetryOnEintrRetriesOnlyEintr =
    test("UniqueFd/retryOnEintrRetriesOnlyEintr") = []
{
    auto calls = 0;

    auto interruptedTwice = eacp::Posix::retryOnEintr(
        [&]
        {
            if (++calls <= 2)
            {
                errno = EINTR;
                return -1;
            }

            return 7;
        });

    check(interruptedTwice == 7 && calls == 3);

    calls = 0;

    auto failed = eacp::Posix::retryOnEintr(
        [&]
        {
            ++calls;
            errno = EBADF;
            return -1;
        });

    check(failed == -1 && calls == 1);
};

auto tSetNonBlockingTogglesOnlyItsFlag =
    test("UniqueFd/setNonBlockingTogglesOnlyItsFlag") = []
{
    auto pipe = eacp::Posix::openCloseOnExecPipe();
    const auto fd = pipe.writeEnd.get();
    const auto blockingFlags = ::fcntl(fd, F_GETFL, 0);

    check(!isNonBlocking(fd));

    check(eacp::Posix::setNonBlocking(fd));
    check(isNonBlocking(fd));
    check(eacp::Posix::setNonBlocking(fd));
    check(isNonBlocking(fd));

    check(eacp::Posix::setNonBlocking(fd, false));
    check(!isNonBlocking(fd));
    check(::fcntl(fd, F_GETFL, 0) == blockingFlags);
    check((::fcntl(fd, F_GETFD) & FD_CLOEXEC) != 0);

    check(!eacp::Posix::setNonBlocking(-1));
};

auto tWouldBlockMatchesEmptyRead = test("UniqueFd/wouldBlockMatchesEmptyRead") = []
{
    auto pipe = openPipe();
    auto byte = char {};

    check(::read(pipe.readEnd.get(), &byte, 1) == -1);
    check(eacp::Posix::wouldBlock(errno));

    check(eacp::Posix::wouldBlock(EAGAIN) && eacp::Posix::wouldBlock(EWOULDBLOCK));
    check(!eacp::Posix::wouldBlock(EINTR) && !eacp::Posix::wouldBlock(0));
};

auto tWakePipeReadableUntilDrained =
    test("UniqueFd/wakePipeReadableUntilDrained") = []
{
    auto wake = eacp::Posix::WakePipe {};

    check(wake.isValid());
    check(isNonBlocking(wake.readFd()));
    check((::fcntl(wake.readFd(), F_GETFD) & FD_CLOEXEC) != 0);
    check(!isReadable(wake.readFd()));

    wake.signal();
    wake.signal();
    check(isReadable(wake.readFd()));

    wake.drain();
    check(!isReadable(wake.readFd()));

    wake.drain();
    check(!isReadable(wake.readFd()));
};
} // namespace UniqueFdTests
