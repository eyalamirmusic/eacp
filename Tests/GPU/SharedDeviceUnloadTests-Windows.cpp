#include "Common.h"

#include <eacp/Core/Process/Process.h>
#include <eacp/Core/Utils/Time.h>

#include <string>

// A plug-in's unload, end to end. SharedDeviceUnloadFixture is a module with
// eacp linked in, as a plug-in built on it is, and SharedDeviceUnloadHost a
// host with no eacp of its own: it loads the module, has it bring up the
// process-wide devices an editor's first frame does - the D3D12 device behind
// GPU::Device::shared(), and the D3D11, Direct2D and DirectComposition devices
// behind the compositor - runs the module's exit and unloads it with
// FreeLibrary, while the process goes on.
//
// What the module still holds then is released by its static destructors,
// which run under the loader lock. A driver that waits there for its worker
// threads to exit waits for ever, since they need that lock to exit, and a
// validator that unloads a plug-in after its editor tests never exits.
//
// The host gets a process of its own because a deadlocked FreeLibrary cannot
// be ended from inside it: even ExitProcess waits for the loader lock. A host
// still running after unloadBudget is killed, and the case fails. The normal
// path takes well under a second.
//
// Self-skips when the host reports that no device came up at all.

using namespace nano;

namespace SharedDeviceUnloadTests
{
namespace
{
constexpr auto unloadBudget = eacp::Time::MS {30000};

// SharedDeviceUnloadHost's exit code when no device came up.
constexpr auto noDeviceExitCode = 77;

struct HostRun
{
    bool exitedInTime = false;
    int exitCode = -1;
    std::string output;
};

// With paths, the module also rasterizes a path whenever it brought the
// devices up.
HostRun runHost(const std::string& mode, int cycles, bool paths)
{
    auto arguments = eacp::Vector<std::string> {
        EACP_SHARED_DEVICE_UNLOAD_FIXTURE, mode, eacp::Strings::toString(cycles)};

    if (paths)
        arguments.add("paths");

    auto host = eacp::Processes::Process {EACP_SHARED_DEVICE_UNLOAD_HOST, arguments};

    auto deadline = eacp::Time::Deadline {unloadBudget};

    while (host.isRunning() && !deadline.expired())
        eacp::Time::sleep(eacp::Time::MS {10});

    auto run = HostRun {};
    run.exitedInTime = !host.isRunning();

    if (!run.exitedInTime)
        host.kill();

    run.exitCode = host.wait();
    run.output = host.output();

    return run;
}

void checkHostUnloads(const std::string& mode, int cycles, bool paths = false)
{
    auto run = runHost(mode, cycles, paths);

    if (run.exitedInTime && run.exitCode == noDeviceExitCode)
        return;

    check(run.exitedInTime,
          eacp::Strings::format("the host was still running after {} ms, so it was "
                                "killed: unloading the module deadlocked. Its "
                                "output:\n{}",
                                unloadBudget.count,
                                run.output));

    check(!run.exitedInTime || run.exitCode == 0, run.output);
}
} // namespace

auto tModuleUnloads =
    test("SharedDeviceUnload/aModuleUnloadsAfterBringingUpTheSharedDevices") = []
{ checkHostUnloads("exit", 1); };

auto tModuleReloads =
    test("SharedDeviceUnload/aModuleUnloadedOnceLoadsAndUnloadsAgain") = []
{ checkHostUnloads("exit", 2); };

// Graphics::releaseSharedDevices from the module exit, as a plug-in format's
// does: the devices go before the unload, and the next use builds them anew.
auto tReleasedModuleReloads =
    test("SharedDeviceUnload/aModuleReleasingTheDevicesBuildsThemAgainAndUnloads") =
        [] { checkHostUnloads("release", 2); };

// The compute kernels GPUWidgets shares between rasterizations hold pipelines
// on the D3D12 device. Once the module exit has released the devices, they hold
// its last references, so a kernel left to a static destructor releases the
// device under the loader lock - the hang pluginval showed for a plug-in whose
// editor draws vector paths. The release takes them too, and the next
// rasterization builds them anew.
auto tRasterizingModuleUnloads =
    test("SharedDeviceUnload/aModuleRasterizingAPathUnloads") = []
{ checkHostUnloads("exit", 2, true); };

auto tRasterizingReleasedModuleReloads = test(
    "SharedDeviceUnload/aModuleReleasingAfterRasterizingAPathBuildsAgainAndUnloads") =
    [] { checkHostUnloads("release", 2, true); };
} // namespace SharedDeviceUnloadTests
