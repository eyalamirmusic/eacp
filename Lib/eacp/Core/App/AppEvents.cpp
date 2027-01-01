#include "AppEvents.h"
#include "App.h"

namespace eacp::Apps
{
namespace
{
Callback s_reopenHandler = [] {};
std::function<void(bool)> s_suspendHandler = [](bool) {};
bool s_suspended = false;
std::function<bool()> s_quitHandler = [] { return true; };
bool s_quitsWithParent = true;
} // namespace

void setReopenHandler(const Callback& handler)
{
    s_reopenHandler = handler ? handler : Callback {[] {}};
}

const Callback& getReopenHandler()
{
    return s_reopenHandler;
}

void setSuspendHandler(std::function<void(bool suspended)> handler)
{
    s_suspendHandler = handler ? std::move(handler) : [](bool) {};
}

void Detail::setSuspended(bool suspended)
{
    if (suspended != s_suspended)
        s_suspendHandler(s_suspended = suspended);
}

void setQuitHandler(std::function<bool()> handler)
{
    if (handler)
        s_quitHandler = std::move(handler);
    else
        s_quitHandler = [] { return true; };
}

void setQuitsWithParent(bool quits)
{
    s_quitsWithParent = quits;
}

bool quitsWithParent()
{
    return s_quitsWithParent;
}

void requestQuit()
{
    if (isSystemPoweringOff() || s_quitHandler())
        quit();
}
} // namespace eacp::Apps
