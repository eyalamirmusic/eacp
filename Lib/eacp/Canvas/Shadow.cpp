#include "Shadow.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace eacp::Canvas
{
namespace
{
constexpr auto weightBits = 14;
constexpr auto weightScale = 1 << weightBits;
constexpr auto leastBlur = 0.5;

// Every weight is 0 from about 13,700 up.
constexpr auto largestRadius = 16384.0;
constexpr auto largestShift = (double) (1 << 24);

int roundedAwayFromZero(double v)
{
    if (std::isnan(v))
        return 0;

    return (int) std::round(std::clamp(v, -largestShift, largestShift));
}

PixelBox grownBox(const PixelBox& box, int across, int along)
{
    return {
        box.left - across, box.top - along, box.right + across, box.bottom + along};
}

PixelBox movedBox(const PixelBox& box, int right, int down)
{
    return {box.left + right, box.top + down, box.right + right, box.bottom + down};
}

// The box of the pixels that are not 0, in the mask's own columns and rows.
PixelBox inkedBox(const Mask& mask)
{
    auto isInk = [](std::uint8_t value) { return value != 0; };
    auto ink = PixelBox {mask.width, mask.height, 0, 0};

    for (auto row = 0; row < mask.height; ++row)
    {
        const auto* first = mask.pixels.data() + row * mask.width;
        const auto* last = first + mask.width;
        const auto* left = std::find_if(first, last, isInk);

        if (left == last)
            continue;

        while (last[-1] == 0)
            --last;

        ink.left = std::min(ink.left, (int) (left - first));
        ink.right = std::max(ink.right, (int) (last - first));
        ink.top = std::min(ink.top, row);
        ink.bottom = row + 1;
    }

    return ink.left < ink.right ? ink : PixelBox {};
}

void addWeighted(
    int* sums, const std::uint8_t* a, const std::uint8_t* b, int weight, int count)
{
    for (auto i = 0; i < count; ++i)
        sums[i] += weight * (a[i] + b[i]);
}

void addWeighted(int* sums, const std::uint8_t* a, int weight, int count)
{
    for (auto i = 0; i < count; ++i)
        sums[i] += weight * a[i];
}

void storeRounded(const int* sums, std::uint8_t* out, int count)
{
    for (auto i = 0; i < count; ++i)
        out[i] = (std::uint8_t) ((sums[i] + weightScale / 2) >> weightBits);
}

// Each row of `rows` in the caster blurred along itself, the output's columns
// starting at `firstColumn`.
Mask blurRows(const Mask& caster,
              const PixelBox& ink,
              const PixelBox& output,
              const Vector<int>& weights)
{
    auto reach = weights.size() - 1;
    auto width = output.right - output.left;
    auto blurred = Mask {width, output.bottom - output.top};

    auto padded = Vector<std::uint8_t> {};
    padded.resize(width + 2 * reach, 0);
    auto from = std::max(ink.left, output.left - reach);
    auto to = std::min(ink.right, output.right + reach);

    if (from >= to)
        return blurred;

    auto sums = Vector<int> {};
    sums.resize(width, 0);

    for (auto row = output.top; row < output.bottom; ++row)
    {
        std::memcpy(padded.data() + from - (output.left - reach),
                    caster.pixels.data() + row * caster.width + from,
                    (std::size_t) (to - from));

        const auto* centre = padded.data() + reach;
        std::fill(sums.begin(), sums.end(), 0);
        addWeighted(sums.data(), centre, weights[0], width);

        for (auto i = 1; i <= reach; ++i)
            addWeighted(sums.data(), centre - i, centre + i, weights[i], width);

        storeRounded(
            sums.data(), blurred.pixels.data() + (row - output.top) * width, width);
    }

    return blurred;
}
} // namespace

ShadowShift shadowShiftOf(const Shadow& shadow)
{
    return {roundedAwayFromZero(shadow.offset.x),
            roundedAwayFromZero(shadow.offset.y)};
}

int shadowRadius(double blur)
{
    if (!(blur >= leastBlur))
        return 0;

    return (int) std::ceil(std::min(blur, largestRadius));
}

Vector<int> shadowWeights(int radius)
{
    if (radius <= 0)
        return {weightScale};

    auto bell = [&](int i)
    {
        auto t = (double) i / radius;
        return std::exp(-2.0 * t * t);
    };

    auto sum = 0.0;

    for (auto i = -radius; i <= radius; ++i)
        sum += bell(i);

    auto weights = Vector<int> {};

    for (auto i = 0; i <= radius; ++i)
    {
        auto weight = (int) std::floor(bell(i) / sum * weightScale);

        if (weight == 0)
            break;

        weights.add(weight);
    }

    return weights;
}

PixelBox shadowedShapeBox(const PixelBox& clip, const Shadow& shadow)
{
    auto shift = shadowShiftOf(shadow);
    auto blur = std::clamp(shadow.blur, 0.0, largestRadius);
    auto margin = roundedAwayFromZero(blur) + 1;
    return grownBox(
        clip, std::abs(shift.right) + margin, std::abs(shift.up) + margin);
}

PixelBox shadowCasterBox(const PixelBox& clip,
                         const Shadow& shadow,
                         const Vector<int>& weights)
{
    auto shift = shadowShiftOf(shadow);
    auto margin = weights.size() + 1;
    return grownBox(movedBox(clip, -shift.right, shift.up), margin, margin);
}

Mask castShadow(const Mask& caster,
                const PixelBox& casterBox,
                const ShadowShift& shift,
                const Vector<int>& weights,
                const PixelBox& landing,
                const PixelBox& frame)
{
    auto shadow = Mask {frame.right - frame.left, frame.bottom - frame.top};
    auto ink = inkedBox(caster);

    if (weights.empty() || ink == PixelBox {})
        return shadow;

    auto reach = weights.size() - 1;
    auto toCanvasColumn = casterBox.left + shift.right;
    auto toCanvasRow = casterBox.top - shift.up;
    auto lit = intersectBoxes(
        movedBox(grownBox(ink, reach, reach), toCanvasColumn, toCanvasRow), landing);

    if (lit == PixelBox {})
        return shadow;

    auto output = movedBox(lit, -toCanvasColumn, -toCanvasRow);
    auto rows = PixelBox {output.left,
                          std::max(ink.top, output.top - reach),
                          output.right,
                          std::min(ink.bottom, output.bottom + reach)};
    auto across = blurRows(caster, ink, rows, weights);
    auto count = across.width;

    auto sums = Vector<int> {};
    sums.resize(count, 0);

    for (auto row = output.top; row < output.bottom; ++row)
    {
        std::fill(sums.begin(), sums.end(), 0);

        auto rowAt = [&](int source) -> const std::uint8_t*
        {
            if (source < rows.top || source >= rows.bottom)
                return nullptr;

            return across.pixels.data() + (source - rows.top) * count;
        };

        if (const auto* centre = rowAt(row))
            addWeighted(sums.data(), centre, weights[0], count);

        for (auto i = 1; i <= reach; ++i)
        {
            const auto* above = rowAt(row - i);
            const auto* below = rowAt(row + i);

            if (above && below)
                addWeighted(sums.data(), above, below, weights[i], count);
            else if (above || below)
                addWeighted(sums.data(), above ? above : below, weights[i], count);
        }

        auto* landed =
            &shadow.at(lit.left - frame.left, row + toCanvasRow - frame.top);
        storeRounded(sums.data(), landed, count);
    }

    return shadow;
}
} // namespace eacp::Canvas
