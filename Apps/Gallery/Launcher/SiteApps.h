#pragma once

#include "../Demo.h"

#include <Miro/Reflect.h>

namespace eacp::Gallery
{
// The web launcher's page is <site>/Gallery/Gallery.html, and apps.json and
// the pages it names are relative to <site>.
constexpr auto siteRoot = std::string_view {"../"};

// What an app of no module is listed under.
constexpr auto standaloneModule = std::string_view {"Apps"};

// One entry of the site's apps.json (eacp_web_app_json in CMake/Web.cmake):
// a demo of any of the site's gallery executables, or an app of its own.
struct SiteApp
{
    std::string name;
    std::string page;
    std::string description;
    std::string module;
    std::string companion;
    bool webgpu = false;
    bool jspi = false;
    bool console = false;

    MIRO_REFLECT(name, page, description, module, companion, webgpu, jspi, console)
};

// The apps of an apps.json as the site's own pages show them: each one's
// description with what it needs after it, and standaloneModule for one of no
// module.
Vector<SiteApp> readSiteApps(std::string_view json);

// Views into the app, which must outlive the demo.
Demo demoFor(const SiteApp& app);

// The page that opens the demo, marked as opened from the gallery: its site
// app's page, or this page running it when the site has no app of its name.
std::string pageFor(const Demo& demo, Span<const SiteApp> site);
} // namespace eacp::Gallery
