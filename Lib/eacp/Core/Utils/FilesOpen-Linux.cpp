#include "Files.h"
#include "FilesPlatform.h"

#include "../Process/Process.h"
#include "../Threads/Thread.h"

#include <memory>

namespace eacp::Detail
{
namespace
{
// Spawned with the path or URL as an argument, never system(): a shell would
// read the metacharacters a file name or URL may contain as its own.
//
// Not a detached Process: those are never reaped, so every call would leave
// a zombie until the app quits. A thread of its own waits for xdg-open
// instead, which usually hands off to the desktop and exits at once, but may
// also run the handler itself and wait for it; either way the caller does
// not.
bool launchXdgOpen(const std::string& target)
{
    if (target.empty())
        return false;

    auto options = Processes::ProcessOptions {};
    options.executable = "xdg-open";
    options.arguments.add(target);
    options.captureOutput = false;

    auto opener = Processes::Process {std::move(options)};

    // launched() also answers true when posix_spawn found no xdg-open to run.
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

// No portable way to select an item: the FileManager1 D-Bus interface is
// Nautilus's and Dolphin's but not every desktop's, so the folder holding it
// is opened instead.
bool revealInFileManager(const FilePath& target)
{
    return launchXdgOpen(Files::revealFallbackDirectory(target).str());
}
} // namespace eacp::Detail
