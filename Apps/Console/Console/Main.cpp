#include <Gallery/Demo.h>
#include <eacp/Core/App/Args.h>
#include <eacp/Core/Core.h>

namespace ConsoleDemo
{
using namespace eacp;

struct App
{
    explicit App(int ticksPerSecond)
        : timer {[&] { update(); }, ticksPerSecond}
    {
    }

    void update()
    {
        LOG(numTimes);

        numTimes++;

        if (numTimes == 4)
            Apps::quit();
    }

    int numTimes = 0;
    Threads::Timer timer;
};
} // namespace ConsoleDemo

EACP_DEMO(Console)
{
    auto ticksPerSecond = 1;

    auto cli =
        eacp::Args::Parser {"Console", "A Timer that logs four ticks and quits."};
    cli.option("--ticks-per-second", ticksPerSecond, "how often the Timer ticks")
        .atLeast(1);

    if (auto code = cli.exitCodeFor(cli.parse(argc, argv)))
        return *code;

    return eacp::Apps::run<ConsoleDemo::App>(ticksPerSecond);
}
