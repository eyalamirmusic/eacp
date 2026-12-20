#include "SiteApps.h"

#include <eacp/Core/Utils/Strings.h>

namespace eacp::Gallery
{
namespace
{
struct SiteManifest
{
    Vector<SiteApp> apps;

    MIRO_REFLECT(apps)
};

std::string withGalleryFlag(std::string_view page)
{
    auto separator = Strings::contains(page, "?") ? "&" : "?";
    return Strings::concat(page, separator, "gallery=1");
}

std::string needsText(const SiteApp& app)
{
    auto needs = Vector<std::string> {};

    if (app.webgpu)
        needs.add("WebGPU");

    if (app.jspi)
        needs.add("JSPI");

    if (!app.companion.empty())
        needs.add(app.companion);

    if (needs.empty())
        return {};

    return Strings::concat("Needs ", Strings::join(needs, ", "), ".");
}

void describe(SiteApp& app)
{
    auto needs = needsText(app);

    if (!needs.empty())
        app.description = app.description.empty()
                              ? needs
                              : Strings::concat(app.description, " ", needs);

    if (app.module.empty())
        app.module = std::string {standaloneModule};
}
} // namespace

Vector<SiteApp> readSiteApps(std::string_view json)
{
    auto manifest = Miro::createFromJSONString<SiteManifest>(std::string {json});

    for (auto& app: manifest.apps)
        describe(app);

    return manifest.apps;
}

Demo demoFor(const SiteApp& app)
{
    return {.name = app.name,
            .description = app.description,
            .module = app.module,
            .kind = app.console ? DemoKind::Console : DemoKind::Window};
}

std::string pageFor(const Demo& demo, Span<const SiteApp> site)
{
    for (auto& app: site)
        if (app.name == demo.name)
            return withGalleryFlag(Strings::concat(siteRoot, app.page));

    return Strings::concat("?arg=--demo&arg=", demo.name, "&gallery=1");
}
} // namespace eacp::Gallery
