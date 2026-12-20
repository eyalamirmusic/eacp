#include "Launcher.h"
#include "LauncherHost.h"
#include "SiteApps.h"

#include <eacp/Core/App/App.h>
#include <eacp/Core/App/AppShell.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/Network/HTTP/HttpAsync.h>

namespace eacp::Gallery
{
namespace
{
// The launcher lists the demos built into this page until the site's apps.json
// arrives, then every demo and app of the site, each opening its own page.
// Opened from file://, or with no apps.json, it keeps its own.
class WebLauncherApp
{
public:
    explicit WebLauncherApp(Span<const Demo> builtInDemos)
        : host(builtInDemos)
        , window(host, launcherWindowOptions())
    {
        auto openDemoPage = [this](const Demo& demo)
        { Apps::openURLInPlace(pageFor(demo, site)); };

        host.view.onLaunch = openDemoPage;

        auto onManifest = [this](const HTTP::Response& response)
        { showSite(response); };

        HTTP::asyncRequest(HTTP::Request {Strings::concat(siteRoot, "apps.json")},
                           onManifest);
    }

    ~WebLauncherApp() { HTTP::cancelAllAsyncRequests(); }

private:
    void showSite(const HTTP::Response& response)
    {
        if (!response.error.empty() || response.statusCode != 200)
            return;

        auto apps = readSiteApps(response.content);

        if (apps.empty())
            return;

        site = apps;
        siteDemos.clear();

        for (auto& app: site)
            siteDemos.add(demoFor(app));

        host.view.setDemos(siteDemos);
    }

    LauncherHost host;
    Graphics::Window window;
    Vector<SiteApp> site;
    Vector<Demo> siteDemos;
};
} // namespace

int runLauncher(Span<const Demo> demos, int argc, char** argv)
{
    Apps::setCommandLineArgs(argc, argv);
    return Apps::run<WebLauncherApp>(demos);
}
} // namespace eacp::Gallery
