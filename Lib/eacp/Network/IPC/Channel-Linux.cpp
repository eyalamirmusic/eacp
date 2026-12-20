#include "ChannelInternal.h"

#include <eacp/Core/Utils/Environment.h>

#include <string>
#include <unistd.h>

namespace eacp::IPC::detail
{

FilePath channelRoot()
{
    if (auto runtime = getEnvValue("XDG_RUNTIME_DIR"); !runtime.empty())
        return FilePath {runtime} / "eacp.channels";

    return FilePath::tempDirectory()
           / ("eacp.channels-" + std::to_string(::getuid()));
}

} // namespace eacp::IPC::detail
