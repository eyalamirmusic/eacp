#pragma once

#include "../Texture/Texture.h"

namespace eacp::GPU
{
// A single-level BGRA8Unorm render target whose pixels another process can map.
// The rules for sharing one: README.md, "A texture shared with another process".
class SharedTexture
{
public:
    // Invalid where isSupported() is false or the device refuses the size.
    SharedTexture(Device& device, int width, int height);

    // Maps memory another SharedTexture allocated, taking its own reference to
    // the handle. Invalid unless it is a BGRA8 image.
    SharedTexture(Device& device, void* nativeMemory);

    static bool isSupported();

    bool isValid() const;

    int width() const;
    int height() const;

    // Lives as long as this object; keep both until the work using it is
    // submitted.
    const Texture& texture() const;

    // An IOSurfaceRef on macOS, null elsewhere and when invalid.
    void* nativeMemory() const;

private:
    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::GPU
