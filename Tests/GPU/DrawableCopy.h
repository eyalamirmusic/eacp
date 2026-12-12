#pragma once

#include "Common.h"

// What DrawableCopyTests and MultiViewFrameTests share: textures to copy a
// frame's picture into, and the clears that make each picture.
namespace DrawableCopy
{
inline eacp::GPU::Texture makeTexture(eacp::GPU::TextureFormat format,
                                      int width,
                                      int height,
                                      bool renderTarget = false,
                                      int samples = 1)
{
    auto descriptor = eacp::GPU::TextureDescriptor {.width = width,
                                                    .height = height,
                                                    .format = format,
                                                    .renderTarget = renderTarget,
                                                    .sampleCount = samples};
    return eacp::GPU::Device::shared().makeTexture(descriptor);
}

// A texture the size and format of the frame's drawable.
inline eacp::GPU::Texture makeCopyTarget(const eacp::GPU::Frame& frame)
{
    const auto size = frame.pixelSize();
    return makeTexture(frame.drawableFormat(), (int) size.x, (int) size.y);
}

inline void clear(eacp::GPU::Frame& frame, const eacp::Graphics::Color& color)
{
    auto pass = frame.beginPass({color});
    pass.end();
}

inline void clear(eacp::GPU::Frame& frame,
                  const eacp::GPU::Texture& target,
                  const eacp::Graphics::Color& color)
{
    auto pass = frame.beginPass(target, {color});
    pass.end();
}
} // namespace DrawableCopy
