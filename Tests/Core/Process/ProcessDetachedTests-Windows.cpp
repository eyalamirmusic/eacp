// Windows OpenSSH runs each session's command in a job object with
// JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE and JOB_OBJECT_LIMIT_BREAKAWAY_OK, so every
// process still in the job ends when the session closes. The test holds such a
// job, as sshd does, and closes it once the launcher inside it has exited.

#include "../Common.h"
#include "ProcessChildModes.h"

#include <cstdlib>

#include <eacp/Core/Utils/WinInclude.h>

using namespace nano;
namespace Proc = eacp::Processes;

namespace
{
constexpr auto detachedSleeperSeconds = "30";
constexpr auto decimalBase = 10;
constexpr auto millisecondsForTheJobToEndItsProcesses = DWORD {1000};
constexpr auto sleeperExitCodeWhenTerminated = UINT {0};

HANDLE createKillOnCloseJobThatAllowsBreakaway()
{
    auto job = CreateJobObjectW(nullptr, nullptr);

    if (job == nullptr)
        return nullptr;

    auto limits = JOBOBJECT_EXTENDED_LIMIT_INFORMATION {};
    limits.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_BREAKAWAY_OK;

    if (!SetInformationJobObject(
            job, JobObjectExtendedLimitInformation, &limits, sizeof limits))
    {
        CloseHandle(job);
        return nullptr;
    }

    return job;
}

bool putProcessInJob(HANDLE job, long processId)
{
    const auto windowsProcessId = static_cast<DWORD>(processId);
    auto process =
        OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, windowsProcessId);

    if (process == nullptr)
        return false;

    const auto assigned = AssignProcessToJobObject(job, process) != FALSE;
    CloseHandle(process);
    return assigned;
}

HANDLE openProcessToWaitForAndTerminate(const std::string& printedProcessId)
{
    const auto processId =
        std::strtol(printedProcessId.c_str(), nullptr, decimalBase);
    const auto windowsProcessId = static_cast<DWORD>(processId);

    return OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, windowsProcessId);
}
} // namespace

auto tDetachedSurvivesKillOnCloseJob =
    test("Process/detached/survivesTheLaunchersKillOnCloseJob") = []
{
    auto job = createKillOnCloseJobThatAllowsBreakaway();
    check(job != nullptr);

    if (job == nullptr)
        return;

    auto launcher = Proc::Process {ProcessChildModes::createChildOptions(
        ProcessChildModes::launchDetachedSleeperOnceInputEnds,
        {detachedSleeperSeconds})};
    check(launcher.launched());
    check(putProcessInJob(job, launcher.id()));

    launcher.closeInput();
    check(launcher.wait() == 0);

    auto sleeper = openProcessToWaitForAndTerminate(launcher.output());
    check(sleeper != nullptr);

    CloseHandle(job);

    if (sleeper == nullptr)
        return;

    check(WaitForSingleObject(sleeper, millisecondsForTheJobToEndItsProcesses)
          == WAIT_TIMEOUT);

    TerminateProcess(sleeper, sleeperExitCodeWhenTerminated);
    CloseHandle(sleeper);
};
