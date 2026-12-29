#include "Common.h"
#include "HarnessOutput.h"

using namespace nano;
using eacp::TemporaryFile;
using eacp::IPC::IfMissing;
using eacp::IPC::Lock;
using eacp::IPC::LockMode;
using eacp::IPC::ScopedLock;
namespace Proc = eacp::Processes;

namespace
{
// Mirrors IpcLockHarness's exit codes.
constexpr auto acquired = 0;
constexpr auto contended = 3;

Proc::ProcessResult
    runHarness(const std::string& name, const std::string& mode, int ms = 0)
{
    auto arguments = eacp::Vector<std::string> {name, mode};

    if (ms > 0)
        arguments.add(eacp::Strings::toString(ms));

    return Proc::run(EACP_IPC_LOCK_HARNESS, arguments);
}

Proc::Process holdInAnotherProcess(const std::string& name, int ms)
{
    return Proc::Process {EACP_IPC_LOCK_HARNESS,
                          {name, "hold", eacp::Strings::toString(ms)}};
}

int trySharedInAnotherProcess(const std::string& name)
{
    return Proc::run(EACP_IPC_LOCK_HARNESS, {name, "try", "shared"}).exitCode;
}

Proc::Process holdSharedInAnotherProcess(const std::string& name, int ms)
{
    return Proc::Process {EACP_IPC_LOCK_HARNESS,
                          {name, "hold", eacp::Strings::toString(ms), "shared"}};
}

// The harness prints "locked" once it genuinely holds the lock.
bool waitUntilHeld(const Proc::Process& harness)
{
    return waitForOutput(harness, "locked");
}
} // namespace

auto tGuardTakesAndReleases = test("Ipc/Lock/guardTakesAndReleases") = []
{
    auto lock = Lock {"eacp.tests.ipc.takesAndReleases"};

    {
        auto guard = ScopedLock {lock};
        check(guard.isLocked());
    }

    auto again = ScopedLock {lock};
    check(again.isLocked());
};

// The platforms disagree underneath: flock() re-locking a handle it already
// owns succeeds, LockFileEx() reports a violation. Both must say no.
auto tNoRecursion = test("Ipc/Lock/secondGuardOnOneLockIsRefused") = []
{
    auto lock = Lock {"eacp.tests.ipc.noRecursion"};

    auto first = ScopedLock {lock};
    check(first.isLocked());

    {
        auto second = ScopedLock {lock};
        check(!second.isLocked());
    }

    // The refused guard must not have released the winner's lock on its way
    // out - the whole point of tracking who actually holds it.
    check(runHarness("eacp.tests.ipc.noRecursion", "try").exitCode == contended);
};

auto tSeparateObjectsContend = test("Ipc/Lock/separateLockObjectsContend") = []
{
    auto first = Lock {"eacp.tests.ipc.twoObjects"};
    auto second = Lock {"eacp.tests.ipc.twoObjects"};

    auto firstGuard = ScopedLock {first};
    check(firstGuard.isLocked());

    auto secondGuard = ScopedLock {second};
    check(!secondGuard.isLocked());
};

auto tDifferentNames = test("Ipc/Lock/differentNamesDoNotContend") = []
{
    auto first = Lock {"eacp.tests.ipc.nameA"};
    auto second = Lock {"eacp.tests.ipc.nameB"};

    auto firstGuard = ScopedLock {first};
    auto secondGuard = ScopedLock {second};

    check(firstGuard.isLocked());
    check(secondGuard.isLocked());
};

auto tExcludesAnotherProcess = test("Ipc/Lock/excludesAnotherProcess") = []
{
    auto lock = Lock {"eacp.tests.ipc.crossProcess"};
    auto guard = ScopedLock {lock};
    check(guard.isLocked());

    auto result = runHarness("eacp.tests.ipc.crossProcess", "try");
    check(result.launched);
    check(result.exitCode == contended);
};

auto tReleasedIsAvailable =
    test("Ipc/Lock/releasedLockIsAvailableToAnotherProcess") = []
{
    auto lock = Lock {"eacp.tests.ipc.released"};

    {
        auto guard = ScopedLock {lock};
        check(guard.isLocked());
    }

    check(runHarness("eacp.tests.ipc.released", "try").exitCode == acquired);
};

// The headline claim: a holder that dies without unlocking strands nothing.
auto tKilledHolderReleases = test("Ipc/Lock/killedHolderReleases") = []
{
    auto name = std::string {"eacp.tests.ipc.killed"};
    auto harness = holdInAnotherProcess(name, 60000);

    check(harness.launched());
    check(waitUntilHeld(harness));

    auto lock = Lock {name};

    {
        auto guard = ScopedLock {lock};
        check(!guard.isLocked());
    }

    harness.kill();
    harness.wait();

    auto guard = ScopedLock {lock, eacp::Time::MS {5000}};
    check(guard.isLocked());
};

auto tTimeoutWaitsForRelease = test("Ipc/Lock/timeoutWaitsForHolderToRelease") = []
{
    auto name = std::string {"eacp.tests.ipc.waitForRelease"};
    auto harness = holdInAnotherProcess(name, 100);

    check(waitUntilHeld(harness));

    auto lock = Lock {name};
    auto guard = ScopedLock {lock, eacp::Time::MS {10000}};

    check(guard.isLocked());
    check(harness.wait() == acquired);
};

auto tTimeoutGivesUp = test("Ipc/Lock/timeoutGivesUp") = []
{
    auto lock = Lock {"eacp.tests.ipc.givesUp"};
    auto guard = ScopedLock {lock};
    check(guard.isLocked());

    check(runHarness("eacp.tests.ipc.givesUp", "wait", 50).exitCode == contended);
};

auto tSharedObjectsCoexist = test("Ipc/Lock/sharedLockObjectsCoexist") = []
{
    auto name = std::string {"eacp.tests.ipc.sharedObjects"};
    auto first = Lock {name};
    auto second = Lock {name};

    auto firstGuard = ScopedLock {first, LockMode::Shared};
    auto secondGuard = ScopedLock {second, LockMode::Shared};

    check(firstGuard.isLocked());
    check(secondGuard.isLocked());
};

auto tSharedGuardsOnOneLock =
    test("Ipc/Lock/sharedGuardsOnOneLockReleaseWithTheLast") = []
{
    auto name = std::string {"eacp.tests.ipc.sharedGuards"};
    auto lock = Lock {name};

    {
        auto first = ScopedLock {lock, LockMode::Shared};
        check(first.isLocked());

        {
            auto second = ScopedLock {lock, LockMode::Shared};
            check(second.isLocked());
        }

        check(runHarness(name, "try").exitCode == contended);
        check(trySharedInAnotherProcess(name) == acquired);
    }

    check(runHarness(name, "try").exitCode == acquired);

    auto exclusive = ScopedLock {lock};
    check(exclusive.isLocked());
};

auto tNoModeChange = test("Ipc/Lock/guardsOnOneLockNeverChangeItsMode") = []
{
    auto name = std::string {"eacp.tests.ipc.noModeChange"};
    auto lock = Lock {name};

    {
        auto shared = ScopedLock {lock, LockMode::Shared};
        check(shared.isLocked());

        auto exclusive = ScopedLock {lock};
        check(!exclusive.isLocked());
        check(trySharedInAnotherProcess(name) == acquired);
    }

    auto exclusive = ScopedLock {lock};
    check(exclusive.isLocked());

    auto shared = ScopedLock {lock, LockMode::Shared};
    check(!shared.isLocked());
    check(trySharedInAnotherProcess(name) == contended);
};

auto tSharedAcrossProcesses =
    test("Ipc/Lock/sharedHoldersInTwoProcessesExcludeExclusive") = []
{
    auto name = std::string {"eacp.tests.ipc.sharedProcesses"};
    auto harness = holdSharedInAnotherProcess(name, 60000);
    check(waitUntilHeld(harness));

    auto lock = Lock {name};

    {
        auto exclusive = ScopedLock {lock};
        check(!exclusive.isLocked());
    }

    auto shared = ScopedLock {lock, LockMode::Shared};
    check(shared.isLocked());

    harness.kill();
    harness.wait();

    check(runHarness(name, "try").exitCode == contended);
};

auto tExclusiveBlocksShared =
    test("Ipc/Lock/exclusiveHolderExcludesSharedInAnotherProcess") = []
{
    auto name = std::string {"eacp.tests.ipc.exclusiveBlocksShared"};
    auto lock = Lock {name};

    {
        auto guard = ScopedLock {lock};
        check(guard.isLocked());
        check(trySharedInAnotherProcess(name) == contended);
    }

    check(trySharedInAnotherProcess(name) == acquired);
};

auto tExclusiveWaitsForShared =
    test("Ipc/Lock/exclusiveTimeoutWaitsForSharedHolder") = []
{
    auto name = std::string {"eacp.tests.ipc.exclusiveWaits"};
    auto harness = holdSharedInAnotherProcess(name, 100);
    check(waitUntilHeld(harness));

    auto lock = Lock {name};
    auto guard = ScopedLock {lock, eacp::Time::MS {10000}};

    check(guard.isLocked());
    check(harness.wait() == acquired);
};

auto tEmptyNameThrows = test("Ipc/Lock/emptyNameThrows") = []
{
    auto threw = false;

    try
    {
        auto lock = Lock {""};
    }
    catch (const eacp::IPC::Error&)
    {
        threw = true;
    }

    check(threw);
};

// A name is folded into a filename, so a separator must not survive to steer
// the lock file out of the lock directory. Both names fold to one file, which
// is what proves the folding happened.
auto tFoldsSeparators = test("Ipc/Lock/foldsPathSeparatorsInNames") = []
{
    auto escaping = Lock {"../eacp.tests.ipc.escape"};
    auto folded = Lock {".._eacp.tests.ipc.escape"};

    auto firstGuard = ScopedLock {escaping};
    check(firstGuard.isLocked());

    auto secondGuard = ScopedLock {folded};
    check(!secondGuard.isLocked());
};

auto tLocksOnOnePath = test("Ipc/Lock/locksOnOnePathContend") = []
{
    auto file = TemporaryFile {".lock"};
    auto path = file.path();
    auto first = Lock {path, IfMissing::Create};
    auto second = Lock {path, IfMissing::Throw};

    {
        auto firstGuard = ScopedLock {first};
        check(firstGuard.isLocked());

        auto secondGuard = ScopedLock {second, eacp::Time::MS {50}};
        check(!secondGuard.isLocked());
        check(runHarness(path.str(), "try").exitCode == contended);
        check(trySharedInAnotherProcess(path.str()) == contended);
    }

    auto secondGuard = ScopedLock {second};
    check(secondGuard.isLocked());
};

auto tSharedLocksOnOnePath =
    test("Ipc/Lock/sharedLocksOnOnePathExcludeExclusive") = []
{
    auto file = TemporaryFile {".lock"};
    auto path = file.path();
    auto first = Lock {path, IfMissing::Create};
    auto second = Lock {path, IfMissing::Create};
    auto third = Lock {path, IfMissing::Create};

    auto firstGuard = ScopedLock {first, LockMode::Shared};
    auto secondGuard = ScopedLock {second, LockMode::Shared};
    check(firstGuard.isLocked());
    check(secondGuard.isLocked());
    check(trySharedInAnotherProcess(path.str()) == acquired);

    auto exclusive = ScopedLock {third};
    check(!exclusive.isLocked());
};

auto tMissingFile = test("Ipc/Lock/missingFileIsReportedAndNotCreated") = []
{
    auto file = TemporaryFile {".lock"};
    auto reportedMissing = false;

    try
    {
        auto lock = Lock {file.path(), IfMissing::Throw};
    }
    catch (const eacp::IPC::MissingFileError&)
    {
        reportedMissing = true;
    }

    check(reportedMissing);
    check(!exists(file.path()));
};

auto tUnopenableFile = test("Ipc/Lock/unopenableFileIsNotReportedMissing") = []
{
    auto missingDirectory = TemporaryFile {};
    auto reportedMissing = false;
    auto threw = false;

    try
    {
        auto lock = Lock {missingDirectory.path() / "a.lock", IfMissing::Create};
    }
    catch (const eacp::IPC::MissingFileError&)
    {
        reportedMissing = true;
    }
    catch (const eacp::IPC::Error&)
    {
        threw = true;
    }

    check(threw);
    check(!reportedMissing);
};

auto tReadOnlyFile = test("Ipc/Lock/fileWithoutWritePermissionCanBeLocked") = []
{
    auto file = TemporaryFile {".lock"};
    auto path = file.path();
    eacp::Files::writeFile(path, "");
    std::filesystem::permissions(eacp::toStdPath(path),
                                 std::filesystem::perms::owner_read);

    auto created = Lock {path, IfMissing::Create};
    auto existing = Lock {path, IfMissing::Throw};

    auto guard = ScopedLock {created};
    check(guard.isLocked());

    auto refused = ScopedLock {existing};
    check(!refused.isLocked());
};
