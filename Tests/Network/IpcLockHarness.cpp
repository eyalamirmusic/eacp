#include <eacp/Network/Network.h>

#include <cstdio>
#include <cstdlib>
#include <string>

// A standalone holder of an IPC::Lock, so the tests can watch one behave
// across a real process boundary - including a holder that is killed rather
// than asked to leave, which is the only way to prove the kernel releases a
// lock nobody unlocked.
//
//   IpcLockHarness <name> try
//   IpcLockHarness <name> wait <milliseconds>
//   IpcLockHarness <name> hold <milliseconds>
//
// A trailing "shared" takes the lock in LockMode::Shared. An absolute path in
// place of the name locks the file there.
namespace
{
constexpr auto acquired = 0;
constexpr auto contended = 3;
constexpr auto failed = 4;

eacp::IPC::Lock openLock(const std::string& nameOrPath)
{
    auto path = eacp::FilePath {nameOrPath};

    if (path.isAbsolute())
        return eacp::IPC::Lock {path, eacp::IPC::IfMissing::Create};

    return eacp::IPC::Lock {nameOrPath};
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 3)
        return failed;

    auto name = std::string {argv[1]};
    auto mode = std::string {argv[2]};
    auto milliseconds = argc > 3 ? std::atoi(argv[3]) : 0;
    auto lockMode = std::string {argv[argc - 1]} == "shared"
                        ? eacp::IPC::LockMode::Shared
                        : eacp::IPC::LockMode::Exclusive;

    try
    {
        auto lock = openLock(name);

        if (mode == "try")
        {
            auto guard = eacp::IPC::ScopedLock {lock, lockMode};
            return guard ? acquired : contended;
        }

        if (mode == "wait")
        {
            auto guard = eacp::IPC::ScopedLock {
                lock, eacp::Time::MS {milliseconds}, lockMode};
            return guard ? acquired : contended;
        }

        if (mode == "hold")
        {
            auto guard = eacp::IPC::ScopedLock {lock, lockMode};

            if (!guard)
                return contended;

            // The parent waits to see this before acting, so a test is timing
            // the lock rather than racing this process's startup.
            std::puts("locked");
            std::fflush(stdout);

            eacp::Time::sleep(eacp::Time::MS {milliseconds});
            return acquired;
        }
    }
    catch (const eacp::IPC::Error&)
    {
        return failed;
    }

    return failed;
}
