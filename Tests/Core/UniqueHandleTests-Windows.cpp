// Windows::UniqueHandle, observed through a pipe: the read end reports a
// broken pipe exactly when every handle on the write end has been closed.

#include "Common.h"
#include <eacp/Core/Utils/UniqueHandle-Windows.h>

#include <utility>

using namespace nano;
using eacp::Windows::UniqueHandle;

namespace UniqueHandleTests
{
namespace
{
struct Pipe
{
    Pipe() { CreatePipe(readEnd.put(), writeEnd.put(), nullptr, 0); }

    UniqueHandle readEnd;
    UniqueHandle writeEnd;
};

bool writeEndClosed(const Pipe& pipe)
{
    auto available = DWORD {0};

    return !PeekNamedPipe(
               pipe.readEnd.get(), nullptr, 0, nullptr, &available, nullptr)
           && GetLastError() == ERROR_BROKEN_PIPE;
}
} // namespace

auto tNullAndInvalidAreEmpty = test("UniqueHandle/nullAndInvalidAreEmpty") = []
{
    auto none = UniqueHandle {};
    auto null = UniqueHandle {nullptr};
    auto invalid = UniqueHandle {INVALID_HANDLE_VALUE};

    check(!none && !none.isValid() && none.get() == nullptr);
    check(!null && null.get() == nullptr);
    check(!invalid && invalid.get() == nullptr);
    check(invalid.release() == nullptr);
};

auto tPutFillsAndResetCloses = test("UniqueHandle/putFillsAndResetCloses") = []
{
    auto pipe = Pipe {};

    check(pipe.readEnd.isValid() && pipe.writeEnd.isValid());
    check(!writeEndClosed(pipe));

    pipe.writeEnd.reset();

    check(!pipe.writeEnd);
    check(writeEndClosed(pipe));
};

auto tDestructionCloses = test("UniqueHandle/destructionCloses") = []
{
    auto pipe = Pipe {};

    {
        auto owner = std::move(pipe.writeEnd);
        check(!pipe.writeEnd && owner.isValid());
        check(!writeEndClosed(pipe));
    }

    check(writeEndClosed(pipe));
};

auto tMoveAssignClosesWhatWasHeld =
    test("UniqueHandle/moveAssignClosesWhatWasHeld") = []
{
    auto first = Pipe {};
    auto second = Pipe {};
    const auto secondWrite = second.writeEnd.get();

    first.writeEnd = std::move(second.writeEnd);

    check(writeEndClosed(first));
    check(!writeEndClosed(second));
    check(first.writeEnd.get() == secondWrite);
    check(!second.writeEnd);
};

auto tReleaseGivesUpOwnership = test("UniqueHandle/releaseGivesUpOwnership") = []
{
    auto pipe = Pipe {};
    auto raw = HANDLE {};

    {
        auto owner = std::move(pipe.writeEnd);
        raw = owner.release();
        check(!owner && raw != nullptr);
    }

    check(!writeEndClosed(pipe));

    UniqueHandle {raw}.reset();
    check(writeEndClosed(pipe));
};

auto tResetToTheSameHandleKeepsIt =
    test("UniqueHandle/resetToTheSameHandleKeepsIt") = []
{
    auto pipe = Pipe {};

    pipe.writeEnd.reset(pipe.writeEnd.get());

    check(pipe.writeEnd.isValid());
    check(!writeEndClosed(pipe));
};
} // namespace UniqueHandleTests
