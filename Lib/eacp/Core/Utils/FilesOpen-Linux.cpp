#include "Files.h"
#include "FilesPlatform.h"

#include "../Process/Process.h"
#include "../Threads/Thread.h"

#include <memory>

namespace eacp::Detail
{
namespace
{
bool launchXdgOpen(const std::string& target)
{
    if (target.empty())
        return false;

    auto options = Processes::ProcessOptions {};
    options.executable = "xdg-open";
    options.arguments.add(target);
    options.captureOutput = false;

    auto opener = Processes::Process {std::move(options)};

    if (opener.id() <= 0)
        return false;

    auto child = std::make_shared<Processes::Process>(std::move(opener));
    Threads::launch([child] { child->wait(); },
                    {.name = "xdg-open Reaper", .joinAtShutdown = false});

    return true;
}
} // namespace

bool openWithSystem(const FilePath& target)
{
    return launchXdgOpen(target.str());
}

bool openUrlWithSystem(const std::string& url)
{
    return launchXdgOpen(url);
}

bool revealInFileManager(const FilePath& target)
{
    return launchXdgOpen(Files::revealFallbackDirectory(target).str());
}
} // namespace eacp::Detail
