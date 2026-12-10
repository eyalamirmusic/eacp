#pragma once

#include <eacp/UI/UI.h>

#include <functional>
#include <optional>
#include <string>
#include <utility>

namespace eacp::Gallery
{
// Every HostStatsBar under `component`, asked to repaint.
void repaintStatsBars(UI::Component& component);

// A host rendered to a PNG with no window, which is how a demo's picture is
// looked at on a machine with nobody at the screen. The host is sized and told
// resized() by hand, since a view in no window is never told and that is where
// it builds its renderers. It renders twice: footers read the frame before, and
// with no event loop to answer their own repaint, `betweenFrames` asks for it.
// Returns the exit code: 0, or 1 when nothing could be rendered.
int saveSnapshot(
    UI::ComponentHost& host,
    float width,
    float height,
    const FilePath& path,
    const std::function<void()>& betweenFrames = [] {});

// The command line of a demo whose one positional is a PNG to snapshot to: the
// exit code to return now (help, a bad argument), or nothing to carry on with.
std::optional<int> parseSnapshotPath(int argc,
                                     char** argv,
                                     std::string name,
                                     std::string description,
                                     FilePath& path);

// The body of a demo that is one host in one window and can also be
// snapshotted: with a path on the command line it renders a `Host` built from
// `hostArgs` at the window's size, repainting its stats bars between the two
// frames, and saves it there; with none it opens the window.
template <typename Host, typename... HostArgs>
int runOrSnapshot(int argc,
                  char** argv,
                  std::string name,
                  std::string description,
                  const Graphics::WindowOptions& options,
                  HostArgs&&... hostArgs)
{
    auto path = FilePath {};

    if (auto code = parseSnapshotPath(
            argc, argv, std::move(name), std::move(description), path))
        return *code;

    if (!path.empty())
    {
        auto host = Host {hostArgs...};
        auto repaintFooters = [&host]
        {
            if (auto* root = host.getRootComponent())
                repaintStatsBars(*root);
        };

        return saveSnapshot(host,
                            (float) options.width,
                            (float) options.height,
                            path,
                            repaintFooters);
    }

    return Graphics::runWindowedApp<Host>(options,
                                          std::forward<HostArgs>(hostArgs)...);
}
} // namespace eacp::Gallery
