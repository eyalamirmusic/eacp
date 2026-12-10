#pragma once

#include <eacp/Core/Utils/Console.h>
#include <eacp/GPU/Device/Device.h>
#include <eacp/Graphics/Graphics.h>

#include <string>
#include <string_view>

// Header-only, for the demos linking eacp-gpu: eacp-gallery itself does not.

namespace eacp::Gallery
{
// True, having said "<demo>: no GPU device available; skipping.", when there is
// no device for a console demo to run on.
inline bool skipWithoutGpu(std::string_view demo)
{
    if (GPU::Device::shared().isValid())
        return false;

    Console::print(std::string {demo} + ": no GPU device available; skipping.");
    return true;
}

// One headless frame of `view` for a `--check`, at one pixel a point. An empty
// image, having printed "no GPU device", when it could not be rendered.
inline Graphics::Image renderOrReport(Graphics::View& view)
{
    auto image = view.renderToImage(1.f);

    if (!image.isValid())
        Console::print("no GPU device");

    return image;
}
} // namespace eacp::Gallery
