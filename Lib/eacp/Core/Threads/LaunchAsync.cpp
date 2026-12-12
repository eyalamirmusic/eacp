#include "LaunchAsync.h"

namespace eacp::Threads::detail
{
std::string getNotStandardExceptionMessage()
{
    return "Threads::launchAsync: work threw an unknown exception";
}

std::string getCancelledBeforeStartingMessage()
{
    return "Threads::launchAsync: cancelled before it started";
}

std::string getRefusedMessage()
{
    return "Threads::launchAsync: refused by a stopping pool or a closing group";
}
} // namespace eacp::Threads::detail
