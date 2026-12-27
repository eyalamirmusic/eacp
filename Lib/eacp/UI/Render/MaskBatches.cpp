#include "MaskBatches.h"

#include "CanvasMask.h"

#include <eacp/GPU/Frame/Frame.h>
#include <eacp/GPU/Texture/Texture.h>

#include <algorithm>

namespace eacp::UI
{
struct CanvasMaskBatch::Rasterizer : Canvas::ParallelRasterizer
{
};

CanvasMaskBatch::CanvasMaskBatch() = default;

void CanvasMaskBatch::begin()
{
    masks.clear();
}

void CanvasMaskBatch::add(const CanvasMask& mask, int x, int y)
{
    masks.add({&mask, x, y});
}

void CanvasMaskBatch::upload(GPU::Frame& frame, const GPU::Texture& target)
{
    auto texelBytes = GPU::bytesPerPixel(target.format());
    auto requests = Vector<Canvas::MaskRequest> {};

    for (const auto& placed: masks)
        requests.add(placed.mask->getRequest());

    auto coverages = rasterizer->rasterize(requests);

    for (auto index = 0; index < masks.size(); ++index)
    {
        const auto& placed = masks[index];
        const auto& coverage = coverages[index];
        const auto* bytes = &coverage.pixels;

        if (texelBytes > 1)
        {
            texels.resize(coverage.pixels.size() * texelBytes);

            for (auto i = 0; i < coverage.pixels.size(); ++i)
                std::fill_n(
                    texels.data() + i * texelBytes, texelBytes, coverage.pixels[i]);

            bytes = &texels;
        }

        auto staged = staging.write(bytes->data(), bytes->size());

        auto layout = GPU::BufferTextureCopy {};
        layout.bufferOffset = staged.offset;
        layout.origin = {placed.x, placed.y};
        layout.size = {coverage.width, coverage.height};

        frame.copy(*staged.buffer, target, layout);
    }

    masks.clear();
}

void MaskBatches::begin(const GPU::Texture& targetToUse)
{
    target = &targetToUse;
    compute.begin(targetToUse);
    canvas.begin();
}

void MaskBatches::rasterize(GPU::Frame& frame)
{
    if (!compute.isEmpty())
    {
        auto pass = frame.beginCompute();
        compute.dispatch(pass);
    }

    canvas.upload(frame, *target);
}
} // namespace eacp::UI
