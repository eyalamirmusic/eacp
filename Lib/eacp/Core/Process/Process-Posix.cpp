#include "Process.h"
#include "SpawnDirectory-Posix.h"
#include "../Threads/Mutex.h"
#include "../Threads/Thread.h"
#include "../Utils/Environment-Posix.h"
#include "../Utils/Logging.h"
#include "../Utils/Time.h"
#include "../Utils/UniqueFd.h"

#include <cerrno>
#include <csignal>
#include <cstdlib>

#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

namespace eacp::Processes
{
namespace
{
void ignoreSigPipeOnce()
{
    [[maybe_unused]] static const auto ignored = []
    {
        std::signal(SIGPIPE, SIG_IGN);
        return true;
    }();
}

// Copies the parent environment and applies overrides (replaced by name, else
// appended). Built in the parent: posix_spawn execs without running arbitrary
// code in the child, so there is no fork/setenv-in-child deadlock hazard.
Vector<std::string> buildEnvironment(const Vector<EnvironmentVariable>& overrides)
{
    auto entries = copyEnvironmentEntries();

    for (const auto& var: overrides)
    {
        auto prefix = var.name + "=";
        auto replaced = false;

        for (auto& entry: entries)
            if (entry.starts_with(prefix))
            {
                entry = prefix + var.value;
                replaced = true;
                break;
            }

        if (!replaced)
            entries.push_back(prefix + var.value);
    }

    return entries;
}

bool startsInGroupOfItsOwn(const ProcessOptions& options)
{
    return (options.newProcessGroup || options.killDescendants) && !options.detached;
}

// Null-terminated char* view over `strings` for the argv/envp the spawn syscall
// requires. The backing strings must outlive the returned pointers.
Vector<char*> toCArray(Vector<std::string>& strings)
{
    auto pointers = Vector<char*> {};

    for (auto& s: strings)
        pointers.push_back(s.data());

    pointers.push_back(nullptr);
    return pointers;
}
} // namespace

struct Process::Native
{
    explicit Native(ProcessOptions options)
        : detached(options.detached)
        , leadsItsOwnGroup(startsInGroupOfItsOwn(options))
        , killsDescendants(options.killDescendants && !options.detached)
        , onOutput(std::move(options.onOutput))
    {
        ignoreSigPipeOnce();

        if (detached)
            options.captureOutput = false;

        launch(options);
    }

    ~Native()
    {
        // A detached child is deliberately left running and unreaped — it
        // outlives this object (and typically this process).
        if (detached)
            return;

        if (isStillOwedAnEnd())
            kill();

        closeInput();
        joinReaders();
        reap(true);
    }

    // A child waited for is done with. One that was not is ended, and with
    // killsDescendants so is what it started, even if the child itself has
    // exited: they may still hold the captured output open.
    bool isStillOwedAnEnd() const
    {
        return killsDescendants ? !waitedFor : isRunning();
    }

    bool launched() const { return pid > 0 || execFailed; }
    long id() const { return (long) pid; }

    bool isRunning() const
    {
        if (pid <= 0)
            return false;

        return !reap(false);
    }

    int wait()
    {
        joinReaders();
        reap(true);
        waitedFor = true;
        return exitCode();
    }

    void terminate() { end(SIGTERM); }

    void kill() { end(SIGKILL); }

    // Sent under the lock reaping takes, so the child cannot be reaped, and its
    // pid reused, between the check and the signal.
    bool requestStop()
    {
        auto lock = Threads::ScopedLock {reapMutex};

        if (pid <= 0 || hasExited())
            return false;

        return ::kill(leadsItsOwnGroup ? -pid : pid, SIGTERM) == 0;
    }

    // The group is signalled under the lock reaping takes, so its leader cannot
    // be reaped, and the group id reused, in between. A leader that has exited
    // but is not yet reaped still holds the id, so whatever it left running in
    // the group is reached.
    void end(int signal)
    {
        if (!killsDescendants)
        {
            if (pid > 0)
                ::kill(pid, signal);

            return;
        }

        auto lock = Threads::ScopedLock {reapMutex};

        if (pid > 0 && !reaped)
            ::kill(-pid, signal);
    }

    bool writeToInput(const std::string& data)
    {
        if (!inputFd)
            return false;

        auto total = 0;
        const auto size = (int) data.size();

        while (total < size)
        {
            auto written = Posix::retryOnEintr(
                [&]
                {
                    return ::write(inputFd.get(),
                                   data.data() + total,
                                   (std::size_t) (size - total));
                });

            if (written < 0)
                return false;

            total += (int) written;
        }

        return true;
    }

    void closeInput() { inputFd.reset(); }

    std::string output() const
    {
        auto lock = Threads::ScopedLock {bufferMutex};
        return outBuffer;
    }

    std::string errorOutput() const
    {
        auto lock = Threads::ScopedLock {bufferMutex};
        return errBuffer;
    }

private:
    // Spawns the child with posix_spawn: the env/argv are built in the parent
    // and stdio is wired through file actions, so no arbitrary code (and no
    // allocation) runs in the child — avoiding the fork-in-a-threaded-process
    // deadlock. posix_spawnp keeps PATH lookup for bare executables.
    static Vector<std::string> argumentsFor(const ProcessOptions& options)
    {
        if (!options.commandLine.empty())
            return tokeniseCommandLine(options.commandLine);

        auto argStrings = Vector<std::string> {options.executable};
        for (const auto& arg: options.arguments)
            argStrings.push_back(arg);

        return argStrings;
    }

    void launch(const ProcessOptions& options)
    {
        auto argStrings = argumentsFor(options);

        if (!options.commandLine.empty()
            && (argStrings.empty() || argStrings.front().empty()))
        {
            LOG("Process: nothing to run in command line '",
                options.commandLine,
                "'");
            return;
        }

        const auto executable = argStrings.front();
        auto envStrings = buildEnvironment(options.environment);

        auto argv = toCArray(argStrings);
        auto envp = toCArray(envStrings);

        auto in = Posix::FdPipe {};
        auto out = Posix::FdPipe {};
        auto err = Posix::FdPipe {};

        const auto merge = options.mergeErrorOutput;

        if (options.captureOutput && !createPipes(in, out, err, !merge))
            return;

        auto actions = posix_spawn_file_actions_t {};
        posix_spawn_file_actions_init(&actions);

        if (options.captureOutput)
        {
            const auto errWriteEnd = merge ? out.writeEnd.get() : err.writeEnd.get();

            posix_spawn_file_actions_adddup2(
                &actions, in.readEnd.get(), STDIN_FILENO);
            posix_spawn_file_actions_adddup2(
                &actions, out.writeEnd.get(), STDOUT_FILENO);
            posix_spawn_file_actions_adddup2(&actions, errWriteEnd, STDERR_FILENO);
        }

        if (!options.workingDirectory.empty()
            && !addSpawnWorkingDirectory(actions, options.workingDirectory))
        {
            LOG("Process: cannot start ",
                executable,
                " in ",
                options.workingDirectory);
            posix_spawn_file_actions_destroy(&actions);
            return;
        }

        auto attr = posix_spawnattr_t {};
        posix_spawnattr_init(&attr);

        setSpawnFlags(attr, actions, options);

        auto result = posix_spawnp(
            &pid, executable.c_str(), &actions, &attr, argv.data(), envp.data());

        posix_spawnattr_destroy(&attr);
        posix_spawn_file_actions_destroy(&actions);

        if (result != 0)
        {
            // posix_spawn reports a missing/non-executable file as a launch error
            // (no child), where fork+execvp produced a child that exited 127.
            // Preserve that 127 "command not found" contract for callers.
            pid = -1;
            execFailed = true;
            return;
        }

        if (options.captureOutput)
            adoptPipes(in, out, err);
    }

    static void setSpawnFlags(posix_spawnattr_t& attr,
                              [[maybe_unused]] posix_spawn_file_actions_t& actions,
                              const ProcessOptions& options)
    {
        auto spawnFlags = short {0};

#if defined(__APPLE__)
        // pipe() and fcntl() are two calls, so a sibling spawned between them
        // inherits the pipe; this flag closes everything not dup2'd onto 0/1/2.
        spawnFlags |= POSIX_SPAWN_CLOEXEC_DEFAULT;

        if (!options.captureOutput)
        {
            for (auto fd: {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO})
                posix_spawn_file_actions_addinherit_np(&actions, fd);
        }
#endif

#if defined(POSIX_SPAWN_SETSID)
        // A detached child becomes its own session leader so it survives the
        // launcher's terminal/session, not just the launcher process.
        if (options.detached)
            spawnFlags |= POSIX_SPAWN_SETSID;
#endif

        // newProcessGroup and killDescendants are ignored for a detached
        // child: where setsid is available it already leads a group, and a
        // session leader cannot change its group.
        if (startsInGroupOfItsOwn(options))
        {
            spawnFlags |= POSIX_SPAWN_SETPGROUP;
            posix_spawnattr_setpgroup(&attr, 0);
        }

        posix_spawnattr_setflags(&attr, spawnFlags);
    }

    // Without a separate error pipe (merged stderr) err is left empty.
    static bool createPipes(Posix::FdPipe& in,
                            Posix::FdPipe& out,
                            Posix::FdPipe& err,
                            bool separateErr)
    {
        in = Posix::openCloseOnExecPipe();

        if (!in.isValid())
            return false;

        out = Posix::openCloseOnExecPipe();

        if (!out.isValid())
            return false;

        if (separateErr)
            err = Posix::openCloseOnExecPipe();

        return !separateErr || err.isValid();
    }

    // Keep the parent ends and stream the child's output; the child's ends were
    // dup'd onto its stdio by the file actions.
    void adoptPipes(Posix::FdPipe& in, Posix::FdPipe& out, Posix::FdPipe& err)
    {
        in.readEnd.reset();
        out.writeEnd.reset();
        inputFd = std::move(in.writeEnd);

        outReader.start([this, fd = out.readEnd.release()]
                        { drain(Posix::UniqueFd {fd}, outBuffer, onOutput); });

        if (err.readEnd)
        {
            err.writeEnd.reset();
            errReader.start([this, fd = err.readEnd.release()]
                            { drain(Posix::UniqueFd {fd}, errBuffer, nullptr); });
        }
    }

    void drain(Posix::UniqueFd fd,
               std::string& dest,
               const std::function<void(std::string_view)>& onChunk)
    {
        char buffer[4096];

        for (;;)
        {
            auto count = Posix::retryOnEintr(
                [&] { return ::read(fd.get(), buffer, sizeof buffer); });

            if (count <= 0)
                break;

            if (onChunk)
                onChunk(std::string_view {buffer, (std::size_t) count});

            auto lock = Threads::ScopedLock {bufferMutex};
            dest.append(buffer, (std::size_t) count);
        }
    }

    void joinReaders()
    {
        outReader.join();
        errReader.join();
    }

    // The blocking wait leaves the child unreaped (WNOWAIT) and holds no lock,
    // so isRunning(), requestStop() and kill() on other threads still answer
    // while one thread waits; the status is then collected once, under the
    // lock, without blocking. A child already reaped is never waited on: its
    // pid may now be another child's. waitid's outcome is only a hint: should
    // it fail, the status is polled instead, still never blocking under the
    // lock.
    bool reap(bool blocking) const
    {
        if (pid <= 0)
            return false;

        if (!blocking)
        {
            auto lock = Threads::ScopedLock {reapMutex};
            return hasExited();
        }

        for (;;)
        {
            {
                auto lock = Threads::ScopedLock {reapMutex};

                if (reapIfExited(WNOHANG))
                    return true;
            }

            if (!waitUntilExited())
                Time::sleep(Time::MS {10});
        }
    }

    bool waitUntilExited() const
    {
        auto info = siginfo_t {};
        auto waitForExit = [&]
        { return waitid(P_PID, (id_t) pid, &info, WEXITED | WNOWAIT); };

        return Posix::retryOnEintr(waitForExit) == 0;
    }

    // Needs reapMutex held. A child whose descendants are to be ended is not
    // reaped here, only observed: until wait() or the destructor has done with
    // its group, the unreaped leader keeps the group's id from being reused.
    bool hasExited() const
    {
        if (!killsDescendants || reaped)
            return reapIfExited(WNOHANG);

        auto info = siginfo_t {};
        auto options = WEXITED | WNOHANG | WNOWAIT;
        auto result = Posix::retryOnEintr(
            [&] { return waitid(P_PID, (id_t) pid, &info, options); });

        if (result != 0)
            return reapIfExited(WNOHANG);

        return info.si_pid != 0;
    }

    // Needs reapMutex held.
    bool reapIfExited(int waitOptions) const
    {
        if (reaped)
            return true;

        if (pid <= 0)
            return false;

        int status = 0;
        auto result =
            Posix::retryOnEintr([&] { return waitpid(pid, &status, waitOptions); });

        if (result == 0)
            return false;

        if (result > 0)
            exitStatus = status;

        reaped = true;
        return true;
    }

    int exitCode() const
    {
        if (execFailed)
            return 127;

        auto lock = Threads::ScopedLock {reapMutex};

        if (!reaped)
            return -1;

        if (WIFEXITED(exitStatus))
            return WEXITSTATUS(exitStatus);

        if (WIFSIGNALED(exitStatus))
            return 128 + WTERMSIG(exitStatus);

        return -1;
    }

    pid_t pid = -1;
    bool execFailed = false; // posix_spawn couldn't exec → report 127
    const bool detached;
    const bool leadsItsOwnGroup;
    const bool killsDescendants;
    const std::function<void(std::string_view)> onOutput;
    Posix::UniqueFd inputFd;

    Threads::Thread outReader {{.name = "Process Stdout"}};
    Threads::Thread errReader {{.name = "Process Stderr"}};

    mutable Threads::Mutex bufferMutex;
    std::string outBuffer;
    std::string errBuffer;

    mutable Threads::Mutex reapMutex;
    mutable bool reaped = false;
    mutable int exitStatus = 0;
    bool waitedFor = false;
};

Process::Process(ProcessOptions options)
    : impl(std::move(options))
{
}

Process::~Process() = default;

bool Process::launched() const
{
    return impl->launched();
}
bool Process::isRunning() const
{
    return impl->isRunning();
}
long Process::id() const
{
    return impl->id();
}

bool Process::writeToInput(const std::string& data)
{
    return impl->writeToInput(data);
}

void Process::closeInput()
{
    impl->closeInput();
}

int Process::wait()
{
    return impl->wait();
}
void Process::terminate()
{
    impl->terminate();
}
void Process::kill()
{
    impl->kill();
}
bool Process::requestStop()
{
    return impl->requestStop();
}

std::string Process::output() const
{
    return impl->output();
}
std::string Process::errorOutput() const
{
    return impl->errorOutput();
}
} // namespace eacp::Processes
