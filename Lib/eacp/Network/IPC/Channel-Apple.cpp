#include "ChannelInternal.h"

#include <string>
#include <unistd.h>

namespace eacp::IPC::detail
{

FilePath channelRoot()
{
    return FilePath {"/tmp"} / ("eacp.channels-" + std::to_string(::getuid()));
}

} // namespace eacp::IPC::detail
