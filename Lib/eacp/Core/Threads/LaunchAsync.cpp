#include "LaunchAsync.h"

namespace eacp::Threads::detail
{
std::string describeCurrentException()
{
    try
    {
        throw;
    }
    catch (const std::exception& e)
    {
        return e.what();
    }
    catch (...)
    {
        return "Threads::launchAsync: work threw an unknown exception";
    }
}

std::string getCancelledBeforeStartingMessage()
{
    return "Threads::launchAsync: cancelled before it started";
}
} // namespace eacp::Threads::detail
