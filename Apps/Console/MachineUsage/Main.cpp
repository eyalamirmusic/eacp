#include <Gallery/Demo.h>
#include <eacp/Core/App/Args.h>
#include <eacp/Core/Core.h>
#include <eacp/Core/Platform/MachineUsage.h>

#include <atomic>

// Logs this process's and the machine's CPU and memory once a second, to be
// read beside top, Activity Monitor or Task Manager.
namespace MachineUsageDemo
{
using namespace eacp;

namespace
{
constexpr auto unavailable = "unavailable";

struct Options
{
    int busyThreads = 0;
    int seconds = 0;
};

std::string describeMebibytes(std::optional<std::uint64_t> bytes)
{
    constexpr auto bytesPerMebibyte = std::uint64_t {1024 * 1024};

    if (!bytes)
        return unavailable;

    return Strings::format("{} MiB", *bytes / bytesPerMebibyte);
}

std::string describeCores(std::optional<double> cores)
{
    if (!cores)
        return unavailable;

    return Strings::format("{:.2f} cores", *cores);
}

std::string describePercentage(std::optional<double> fraction)
{
    constexpr auto percent = 100.0;

    if (!fraction)
        return unavailable;

    return Strings::format("{:.1f}%", *fraction * percent);
}
} // namespace

struct App
{
    explicit App(const Options& optionsToUse)
        : options(optionsToUse)
    {
        if (!Platform::hasThreads())
            return;

        for (auto index = 0; index < options.busyThreads; ++index)
            busyThreads.create([this] { burnOneCore(); });
    }

    ~App() { keepBurning = false; }

    void burnOneCore() const
    {
        while (keepBurning)
            Threads::spinPause();
    }

    void update()
    {
        const auto load = meter.measureSinceLastCall();
        const auto memory = Platform::getMemoryUsage();

        LOGF("process: CPU {}, memory {} | machine: CPU {}, memory {} of {}",
             describeCores(load.processCores),
             describeMebibytes(memory.processBytes),
             describePercentage(load.systemFraction),
             describeMebibytes(memory.systemUsedBytes),
             describeMebibytes(memory.systemTotalBytes));

        ++elapsedSeconds;

        if (elapsedSeconds == options.seconds)
            Apps::quit();
    }

    Options options;
    int elapsedSeconds = 0;
    std::atomic<bool> keepBurning {true};
    Vector<Threads::Thread> busyThreads;
    Platform::CpuLoadMeter meter;
    Threads::Timer timer {[this] { update(); }, 1};
};
} // namespace MachineUsageDemo

EACP_DEMO(MachineUsage)
{
    auto options = Options {};

    auto cli =
        Args::Parser {"MachineUsage", "Logs CPU and memory use once a second."};
    cli.option("--busy-threads", options.busyThreads, "threads to keep spinning")
        .atLeast(0);
    cli.option("--seconds", options.seconds, "seconds to run for; 0 never quits")
        .atLeast(0);

    if (auto code = cli.exitCodeFor(cli.parse(argc, argv)))
        return *code;

    return Apps::run<App>(options);
}
