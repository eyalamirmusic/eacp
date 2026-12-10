#include "HostSnapshot.h"
#include "HostStatsBar.h"

#include <eacp/Core/App/Args.h>

namespace eacp::Gallery
{
void repaintStatsBars(UI::Component& component)
{
    if (auto* bar = dynamic_cast<HostStatsBar*>(&component))
        bar->repaint();

    for (auto* child: component.getChildren())
        repaintStatsBars(*child);
}

int saveSnapshot(UI::ComponentHost& host,
                 float width,
                 float height,
                 const FilePath& path,
                 const std::function<void()>& betweenFrames)
{
    host.setBounds({0.f, 0.f, width, height});
    host.resized();

    host.renderToImage(host.backingScale());
    betweenFrames();

    auto image = host.renderToImage(host.backingScale());

    if (!image.isValid())
        return 1;

    image.save(path);

    return 0;
}

std::optional<int> parseSnapshotPath(
    int argc, char** argv, std::string name, std::string description, FilePath& path)
{
    auto cli = Args::Parser {std::move(name), std::move(description)};
    cli.positional(
        path, "snapshot", "render one frame to this PNG and exit, with no window");

    return cli.exitCodeFor(cli.parse(argc, argv));
}
} // namespace eacp::Gallery
