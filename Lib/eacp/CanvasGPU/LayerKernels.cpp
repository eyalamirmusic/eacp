#include "LayerKernels.h"

namespace eacp::CanvasGPU
{
using namespace GPU;

ClearKernel::ClearKernel()
{
    compile();
}

void ClearKernel::define()
{
    auto pixel = var(threadId() + firstPixel);
    auto clear = [&] { write(target, pixel.get(), 0u); };
    ifThen(pixel.get() < pixelCount, clear);
}

void LandingKernelBase::definePixel(
    const std::function<UInt(const Pixels& pixels)>& land)
{
    auto thread = var(threadId() + firstPixel);
    auto index = var(select(thread.get() < pixelCount, thread.get(), firstPixel));

    auto landPixel = [&]
    {
        auto x = var(rectLeft + index.get() % rectWidth);
        auto y = var(rectTop + index.get() / rectWidth);
        auto clipAt =
            var(select(clipped != 0u, clipBase + y.get() * clipWidth + x.get(), 0u));
        auto coverage = var(select(clipped != 0u, clip[clipAt.get()], 255u));

        auto blendOver = [&]
        {
            auto source = var(layer[layerBase + y.get() * layerWidth + x.get()]);
            auto at = var(targetBase + y.get() * targetWidth + x.get());
            auto destination = var(target[at.get()]);
            write(target,
                  at.get(),
                  land({destination.get(), source.get(), coverage.get(), blend}));
        };
        ifThen(coverage.get() != 0u, blendOver);
    };
    ifThen(thread.get() < pixelCount, landPixel);
}

LandingKernel::LandingKernel()
{
    compile();
}

void LandingKernel::define()
{
    auto land = [&](const Pixels& pixels)
    { return basicShadingBlend(pixels, alpha); };
    definePixel(land);
}

AdvancedLandingKernel::AdvancedLandingKernel()
{
    compile();
}

void AdvancedLandingKernel::define()
{
    auto land = [&](const Pixels& pixels)
    {
        auto result = var(pixels.destination);
        auto asLayer = [&] { result = advancedLayerBlend(pixels); };
        auto asShading = [&] { result = advancedShadingBlend(pixels, alpha); };
        ifThen(byLayerRule != 0u, asLayer, asShading);
        return result.get();
    };
    definePixel(land);
}
} // namespace eacp::CanvasGPU
