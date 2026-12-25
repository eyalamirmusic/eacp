#include "AreaDownscaler.h"

#include <algorithm>

namespace eacp::Graphics::detail
{
namespace
{
std::uint8_t roundedQuotient(std::uint64_t sum, std::uint64_t weight)
{
    return static_cast<std::uint8_t>((sum + weight / 2) / weight);
}
} // namespace

AreaDownscaler::AreaDownscaler(ImageSize sourceToUse,
                               ImageSize targetToUse,
                               AreaAverage averageToUse)
    : source(sourceToUse)
    , target(targetToUse)
    , average(averageToUse)
    , rowSums(targetToUse.width)
    , targetSums(targetToUse.width)
    , targetRowWeightLeft(sourceToUse.height)
    , pixels(targetToUse.width * targetToUse.height * 4)
{
}

template <typename AddPixel>
void AreaDownscaler::sumRow(const std::uint8_t* rgba, AddPixel addPixel)
{
    const auto pixelWeight = target.width;
    const auto* pixel = rgba;
    auto carriedWeight = 0;

    for (auto& sums: rowSums)
    {
        sums = {};
        auto weightLeft = source.width;

        if (carriedWeight > 0)
        {
            addPixel(sums, pixel, carriedWeight);
            weightLeft -= carriedWeight;
            pixel += 4;
        }

        auto wholePixels = weightLeft / pixelWeight;
        auto whole = Sums {};
        for (const auto* end = pixel + static_cast<std::ptrdiff_t>(wholePixels) * 4;
             pixel != end;
             pixel += 4)
            addPixel(whole, pixel, 1);

        for (auto channel = 0; channel < 3; ++channel)
            sums.color[channel] += whole.color[channel] * pixelWeight;
        sums.alpha += whole.alpha * pixelWeight;

        weightLeft -= wholePixels * pixelWeight;
        carriedWeight = 0;

        if (weightLeft > 0)
        {
            addPixel(sums, pixel, weightLeft);
            carriedWeight = pixelWeight - weightLeft;
        }
    }
}

void AreaDownscaler::accumulateRow(int weight)
{
    for (auto x = 0; x < target.width; ++x)
    {
        for (auto channel = 0; channel < 3; ++channel)
            targetSums[x].color[channel] += rowSums[x].color[channel] * weight;
        targetSums[x].alpha += rowSums[x].alpha * weight;
    }
}

void AreaDownscaler::writeTargetRow()
{
    auto totalWeight = static_cast<std::uint64_t>(source.width)
                       * static_cast<std::uint64_t>(source.height);
    auto* out =
        pixels.data() + static_cast<std::size_t>(nextTargetRow) * target.width * 4;

    for (auto& sums: targetSums)
    {
        auto alpha = roundedQuotient(sums.alpha, totalWeight);
        auto isPremultiplied = average == AreaAverage::premultiplied;
        auto colorWeight = isPremultiplied ? sums.alpha : totalWeight;
        auto hasColor = !isPremultiplied || alpha > 0;

        for (auto channel = 0; channel < 3; ++channel)
            out[channel] = hasColor
                               ? roundedQuotient(sums.color[channel], colorWeight)
                               : std::uint8_t {0};
        out[3] = alpha;

        out += 4;
        sums = {};
    }

    ++nextTargetRow;
}

void AreaDownscaler::addRow(const std::uint8_t* rgba)
{
    if (average == AreaAverage::premultiplied)
        sumRow(rgba,
               [](Sums& sums, const std::uint8_t* pixel, int weight)
               {
                   auto alpha = static_cast<std::uint64_t>(pixel[3]) * weight;
                   for (auto channel = 0; channel < 3; ++channel)
                       sums.color[channel] += pixel[channel] * alpha;
                   sums.alpha += alpha;
               });
    else
        sumRow(rgba,
               [](Sums& sums, const std::uint8_t* pixel, int weight)
               {
                   auto scale = static_cast<std::uint64_t>(weight);
                   for (auto channel = 0; channel < 3; ++channel)
                       sums.color[channel] += pixel[channel] * scale;
                   sums.alpha += pixel[3] * scale;
               });

    auto weightLeft = target.height;
    while (weightLeft > 0)
    {
        auto weight = std::min(weightLeft, targetRowWeightLeft);
        accumulateRow(weight);
        weightLeft -= weight;
        targetRowWeightLeft -= weight;

        if (targetRowWeightLeft == 0)
        {
            writeTargetRow();
            targetRowWeightLeft = source.height;
        }
    }
}

Image AreaDownscaler::finish()
{
    return {target.width, target.height, std::move(pixels)};
}

Image downscaleByArea(const std::uint8_t* rgba,
                      std::size_t stride,
                      ImageSize source,
                      ImageSize target,
                      AreaAverage average)
{
    auto downscaler = AreaDownscaler {source, target, average};
    for (auto y = 0; y < source.height; ++y)
        downscaler.addRow(rgba + static_cast<std::size_t>(y) * stride);

    return downscaler.finish();
}

Image downscaleByArea(const Image& image, ImageSize target)
{
    auto size = ImageSize {image.width(), image.height()};
    if (size == target)
        return image;

    return downscaleByArea(image.pixels().data(),
                           static_cast<std::size_t>(size.width) * 4,
                           size,
                           target);
}

} // namespace eacp::Graphics::detail
