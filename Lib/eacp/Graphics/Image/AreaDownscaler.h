#pragma once

#include "Image.h"

#include <cstddef>
#include <cstdint>

namespace eacp::Graphics::detail
{

enum class AreaAverage
{
    premultiplied,

    // Each channel on its own, so colour under alpha 0 counts too.
    independentChannels
};

// Averages rows of straight RGBA into a smaller image as they arrive, holding
// only the target and two rows of sums.
class AreaDownscaler
{
public:
    // target must be valid and no larger than source on either side.
    AreaDownscaler(ImageSize sourceToUse,
                   ImageSize targetToUse,
                   AreaAverage averageToUse = AreaAverage::premultiplied);

    // Call source.height times, top row first.
    void addRow(const std::uint8_t* rgba);

    // Call once, after the last row.
    Image finish();

private:
    struct Sums
    {
        std::uint64_t color[3] = {};
        std::uint64_t alpha = 0;
    };

    template <typename AddPixel>
    void sumRow(const std::uint8_t* rgba, AddPixel addPixel);

    void accumulateRow(int weight);
    void writeTargetRow();

    ImageSize source;
    ImageSize target;
    AreaAverage average;

    Vector<Sums> rowSums;
    Vector<Sums> targetSums;
    int targetRowWeightLeft;
    int nextTargetRow = 0;
    ImageData pixels;
};

// The same constraints on target. Rows are `stride` bytes apart.
Image downscaleByArea(const std::uint8_t* rgba,
                      std::size_t stride,
                      ImageSize source,
                      ImageSize target,
                      AreaAverage average = AreaAverage::premultiplied);

Image downscaleByArea(const Image& image, ImageSize target);

} // namespace eacp::Graphics::detail
