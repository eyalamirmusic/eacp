#include "SVGImage.h"

#include "SVGComponent.h"
#include "SVGImageHost.h"
#include "XMLParser.h"

#include <eacp/GPU/Device/Device.h>
#include <eacp/Graphics/Image/Image.h>

namespace eacp::SVG
{
namespace
{
constexpr auto mostShapesInAKeptHost = 1024;

bool growsBuffersOfItsHost(const SVGComponent& document)
{
    return document.getMeshedShapeCount() > 0
           || document.getShapeCount() + document.getImageCount()
                  > mostShapesInAKeptHost;
}
} // namespace

Graphics::Image renderToImage(const SVGElement& root, int width, int height)
{
    if (width <= 0 || height <= 0 || !GPU::Device::shared().isValid())
        return {};

    auto lease = Detail::ImageHostLease {width, height};
    auto& host = lease.getHost();
    auto document = SVGComponent {};

    host.setRootComponent(document);
    document.setDocument(root);

    auto image = host.renderToImage(1.f);

    if (image.isValid() && !growsBuffersOfItsHost(document))
        lease.keepHost();

    return image;
}

Graphics::Image renderToImage(std::string_view markup, int width, int height)
{
    auto root = parseXML(markup);

    if (!root.has_value())
        return {};

    return renderToImage(*root, width, height);
}
} // namespace eacp::SVG
