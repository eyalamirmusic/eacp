#include "SVGImageHost.h"

#include <eacp/Core/App/Shutdown.h>
#include <eacp/Core/Threads/ThreadUtils.h>
#include <eacp/Core/Utils/Singleton.h>
#include <eacp/Graphics/Graphics/SharedDevices.h>

#include <cstdint>
#include <utility>

namespace eacp::SVG::Detail
{
namespace
{
constexpr auto pixelsOfALargePicture = std::int64_t {256} * 256;

struct KeptImageHost
{
    void keep(OwningPointer<UI::ComponentHost> returned)
    {
        host = std::move(returned);

        if (!std::exchange(releasesAtShutdown, true))
            Apps::addShutdownCallback(
                []
                {
                    get().releasesAtShutdown = false;
                    releaseKeptImageHost();
                });

        if (!std::exchange(releasesWithDevices, true))
            Graphics::addSharedDevicesReleaseListener(releaseKeptImageHost);
    }

    static KeptImageHost& get() { return Singleton::getImmortal<KeptImageHost>(); }

    OwningPointer<UI::ComponentHost> host;
    bool releasesAtShutdown = false;
    bool releasesWithDevices = false;
};

OwningPointer<UI::ComponentHost> makeImageHost()
{
    auto host = makeOwned<UI::ComponentHost>();
    host->setBackgroundColour({0.f, 0.f, 0.f, 0.f});
    host->setAnimationClockEnabled(false);
    return host;
}

bool isLargePicture(int width, int height)
{
    return std::int64_t {width} * height >= pixelsOfALargePicture;
}
} // namespace

ImageHostLease::ImageHostLease(int width, int height)
    : canKeep(Threads::isMainThread() && !isLargePicture(width, height))
{
    if (canKeep)
        host = std::move(KeptImageHost::get().host);

    if (host == nullptr)
        host = makeImageHost();

    host->setBounds(
        {0.f, 0.f, static_cast<float>(width), static_cast<float>(height)});

    // Builds the host's renderers; a view outside a window is never laid out.
    host->resized();
}

ImageHostLease::~ImageHostLease()
{
    if (!keeping || findKeptImageHost() != nullptr)
        return;

    host->forgetContent();
    KeptImageHost::get().keep(std::move(host));
}

UI::ComponentHost& ImageHostLease::getHost()
{
    return *host;
}

void ImageHostLease::keepHost()
{
    keeping = canKeep;
}

UI::ComponentHost* findKeptImageHost()
{
    return KeptImageHost::get().host.get();
}

void releaseKeptImageHost()
{
    auto released = std::move(KeptImageHost::get().host);
}
} // namespace eacp::SVG::Detail
