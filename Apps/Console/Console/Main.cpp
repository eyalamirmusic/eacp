#include <Gallery/Demo.h>
#include <eacp/Core/Core.h>

namespace ConsoleDemo
{
using namespace eacp;

struct App
{
    void update()
    {
        LOG(numTimes);

        numTimes++;

        if (numTimes == 4)
            Apps::quit();
    }

    int numTimes = 0;
    Threads::Timer timer {[&] { update(); }, 1};
};
} // namespace ConsoleDemo

EACP_DEMO(Console)
{
    return eacp::Apps::run<App>();
}
