#pragma once

namespace eacp::GPU
{
struct GPUViewSettings
{
    enum class Field
    {
        SampleCount,
        DepthStencil,
        Continuous,
        ReadableDrawable,
        Transparent,
        MaxFps,
        FramesInFlight,
        RenderScale
    };

    int sampleCount = 4;
    bool depth = false;
    bool stencil = false;
    bool continuous = false;
    bool readableDrawable = false;
    bool transparent = false;
    int maxFps = 0;
    int framesInFlight = 2;
    float renderScale = 1.f;
};
} // namespace eacp::GPU
