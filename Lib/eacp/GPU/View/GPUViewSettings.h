#pragma once

namespace eacp::GPU
{
enum class PresentPacing
{
    PlatformDefault,
    WaitForDisplay,
    // Frames may tear or be dropped.
    DontWait
};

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
        RenderScale,
        PresentPacing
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
    GPU::PresentPacing presentPacing = GPU::PresentPacing::PlatformDefault;
};
} // namespace eacp::GPU
