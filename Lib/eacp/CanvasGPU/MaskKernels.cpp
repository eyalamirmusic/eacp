#include "MaskKernels.h"

#include <algorithm>
#include <cmath>

namespace eacp::CanvasGPU
{
using namespace GPU;
using Canvas::PixelBox;

namespace
{
constexpr auto largestPieceSide = 256;

// A window may hold this many words for each texel copied into it, and these more.
constexpr std::int64_t windowWordsPerTexel = 4;
constexpr std::int64_t spareWindowWords = std::int64_t {1} << 14;

std::int64_t areaOfBox(const PixelBox& box)
{
    return (std::int64_t) (box.right - box.left) * (box.bottom - box.top);
}

PixelBox boxAroundBoth(const PixelBox& a, const PixelBox& b)
{
    return {std::min(a.left, b.left),
            std::min(a.top, b.top),
            std::max(a.right, b.right),
            std::max(a.bottom, b.bottom)};
}

bool boxesOverlap(const PixelBox& a, const PixelBox& b)
{
    return a.left < b.right && b.left < a.right && a.top < b.bottom
           && b.top < a.bottom;
}
} // namespace

int MaskPlan::largestSide(std::int64_t mostFuel)
{
    constexpr auto fuelPerPixel = 3.0;
    auto side = (int) std::sqrt((double) mostFuel / fuelPerPixel);
    return std::clamp(side, 1, largestPieceSide);
}

int MaskPlan::depthOf(const PixelBox& box) const
{
    auto depth = 0;

    for (const auto& placed: pieces)
        if (placed.depth >= depth && boxesOverlap(placed.piece.box, box))
            depth = placed.depth + 1;

    return depth;
}

std::optional<int> MaskPlan::findWindow(const PixelBox& box, int depth) const
{
    if (!sharesWindows)
        return std::nullopt;

    for (auto i = windows.size() - 1; i >= 0; --i)
    {
        const auto& window = windows[i];

        if (window.depth != depth)
            continue;

        auto grown = areaOfBox(boxAroundBoth(window.box, box));
        auto held = window.texels + areaOfBox(box);

        if (grown <= windowWordsPerTexel * held + spareWindowWords)
            return i;

        return std::nullopt;
    }

    return std::nullopt;
}

bool MaskPlan::add(const MaskPiece& piece, std::int64_t mostFuel)
{
    if (pieces.size() >= mostPieces)
        return false;

    auto depth = depthOf(piece.box);
    auto found = findWindow(piece.box, depth);
    auto area = areaOfBox(piece.box);
    auto grown = found ? boxAroundBoth(windows[*found].box, piece.box) : piece.box;
    auto added = areaOfBox(grown) - (found ? areaOfBox(windows[*found].box) : 0);

    if (!isEmpty() && fuel() + area + 2 * added > mostFuel)
        return false;

    if (!found)
    {
        found = windows.size();
        windows.add({.box = piece.box, .depth = depth});
    }

    auto& window = windows[*found];
    window.box = grown;
    window.texels += area;
    texels += area;
    coverageWords += added;
    pieces.add({piece, depth, *found});
    return true;
}

void MaskPlan::finish()
{
    auto base = std::int64_t {0};
    auto order = Vector<int> {};

    for (auto i = 0; i < windows.size(); ++i)
        order.add(i);

    auto isLower = [&](int a, int b) { return windows[a].depth < windows[b].depth; };
    std::stable_sort(order.begin(), order.end(), isLower);

    auto ordered = Vector<Window> {};
    auto placeOf = Vector<int> {};
    placeOf.resize(windows.size(), 0);

    for (auto i: order)
    {
        placeOf[i] = ordered.size();
        ordered.add(windows[i]);
        ordered.back().coverageBase = base;
        base += areaOfBox(windows[i].box);
    }

    windows = ordered;

    for (auto& placed: pieces)
        placed.window = placeOf[placed.window];
}

void MaskPlan::addRecords(Vector<std::uint32_t>& words,
                          std::int64_t firstCoverage) const
{
    auto firstTexelOfPiece = std::int64_t {0};

    for (const auto& placed: pieces)
    {
        const auto& box = placed.piece.box;
        const auto& window = windows[placed.window];
        auto windowWidth = (std::int64_t) window.box.right - window.box.left;
        auto corner = firstCoverage + window.coverageBase
                      + (box.top - window.box.top) * windowWidth
                      + (box.left - window.box.left);

        for (auto value: {firstTexelOfPiece,
                          (std::int64_t) box.right - box.left,
                          (std::int64_t) placed.piece.sourceLeft,
                          (std::int64_t) placed.piece.sourceTop,
                          corner,
                          windowWidth})
            words.add((std::uint32_t) value);

        firstTexelOfPiece += areaOfBox(box);
    }
}

void PieceKernelBase::definePieces(const WordOfTexel& wordOf)
{
    auto thread = var(threadId() + firstTexel);

    auto writeTexel = [&]
    {
        auto wordsPerRecord = (unsigned) MaskPlan::recordWords;
        auto low = var(0u);
        auto high = var(recordCount - 1u);

        auto halve = [&]
        {
            auto middle = var((low.get() + high.get() + 1u) >> 1u);
            auto firstOfMiddle =
                var(records[recordBase + middle.get() * wordsPerRecord]);
            ifThen(
                firstOfMiddle.get() <= thread.get(),
                [&] { low = middle.get(); },
                [&] { high = middle.get() - 1u; });
        };
        loop(low.get() < high.get(), halve);

        auto record = var(recordBase + low.get() * wordsPerRecord);
        auto field = [&](unsigned word) { return records[record.get() + word]; };
        auto texel = var(thread.get() - field(0u));
        auto width = var(field(1u));
        auto x = var(texel.get() % width.get());
        auto y = var(texel.get() / width.get());
        auto column = var(field(2u) + x.get());
        auto row = var(field(3u) + y.get());
        write(coverage,
              field(4u) + y.get() * field(5u) + x.get(),
              wordOf(column.get(), row.get()));
    };
    ifThen(thread.get() < texelCount, writeTexel);
}

MaskCopyKernel::MaskCopyKernel()
{
    compile();
}

void MaskCopyKernel::define()
{
    auto copied = [&](const UInt& column, const UInt& row)
    {
        auto value = fetch(masks, int2(toInt(column), toInt(row)));
        return packUnorm8x4(value) & texelBits;
    };
    definePieces(copied);
}

SampleKernelBase::SampleKernelBase()
{
    image.sampling = {TextureFilter::Linear, TextureAddressMode::Clamp};
}

Float4 SampleKernelBase::sampledTexel(const UInt& column, const UInt& row)
{
    auto pixel = float2(toFloat(column), toFloat(row));
    auto uv = var(clamp(firstUV + pixel * uvStep, 0.f, 1.f));
    return sampleLevel(image, uv.get(), level);
}

void SampleKernelBase::setPlacementAndColours(const PixelSampling& sampling)
{
    firstUV = sampling.firstUV;
    uvStep = sampling.step;
    level = sampling.level;
    tint = sampling.tint;
    mixColour = sampling.mix;
}

void SampleKernelBase::setPremultipliedTint(const Array<float, 4>& straightTint)
{
    auto fade = std::min(straightTint[3], 1.f);
    tint = Array {straightTint[0], straightTint[1], straightTint[2], fade};
}

UInt SampleKernelBase::straightColour(const Float4& texel)
{
    auto tinted = var(texel * tint);
    auto colour = var(mix(tinted.get().xyz(), mixColour.xyz(), mixColour.w()));
    auto straight = float4(
        colour.get().x(), colour.get().y(), colour.get().z(), tinted.get().w());
    return packUnorm8x4(clamp(straight, 0.f, 1.f));
}

UInt SampleKernelBase::premultipliedColour(const Float4& texelToUse,
                                           const Float& leastAlpha)
{
    auto texel = var(texelToUse);
    auto alpha = var(max(texel.get().w(), leastAlpha) * tint.w());
    auto tinted = texel.get().xyz() * tint.xyz() * tint.w();
    auto mixed = mix(tinted, mixColour.xyz() * alpha.get(), mixColour.w());
    auto colour = var(clamp(mixed, 0.f, alpha.get()));
    return packUnorm8x4(
        float4(colour.get().x(), colour.get().y(), colour.get().z(), alpha.get()));
}

TextureSampleKernel::TextureSampleKernel()
{
    compile();
}

void TextureSampleKernel::define()
{
    auto sampled = [&](const UInt& column, const UInt& row)
    { return straightColour(sampledTexel(column, row)); };
    definePieces(sampled);
}

void TextureSampleKernel::setSampling(const PixelSampling& sampling)
{
    setPlacementAndColours(sampling);
}

PremultipliedSampleKernel::PremultipliedSampleKernel()
{
    compile();
}

void PremultipliedSampleKernel::define()
{
    auto sampled = [&](const UInt& column, const UInt& row)
    { return premultipliedColour(sampledTexel(column, row), leastAlpha); };
    definePieces(sampled);
}

void PremultipliedSampleKernel::setSampling(const PixelSampling& sampling)
{
    setPlacementAndColours(sampling);
    setPremultipliedTint(sampling.tint);
    leastAlpha = sampling.isOpaque ? 1.f : 0.f;
}

Float4 TransformedSampleKernelBase::transformedTexel(const UInt& column,
                                                     const UInt& row)
{
    auto across = toFloat(column) * uvStep;
    auto down = toFloat(row) * uvDownStep;
    auto uv = var(clamp(firstUV + across + down, leastUV, greatestUV));
    return sampleLevel(image, uv.get(), level);
}

void TransformedSampleKernelBase::setTransformedPlacement(
    const PixelSampling& sampling)
{
    setPlacementAndColours(sampling);
    uvDownStep = sampling.downStep;
    leastUV = sampling.leastUV;
    greatestUV = sampling.greatestUV;
}

TransformedTextureSampleKernel::TransformedTextureSampleKernel()
{
    compile();
}

void TransformedTextureSampleKernel::define()
{
    auto sampled = [&](const UInt& column, const UInt& row)
    { return straightColour(transformedTexel(column, row)); };
    definePieces(sampled);
}

void TransformedTextureSampleKernel::setSampling(const PixelSampling& sampling)
{
    setTransformedPlacement(sampling);
}

TransformedPremultipliedSampleKernel::TransformedPremultipliedSampleKernel()
{
    compile();
}

void TransformedPremultipliedSampleKernel::define()
{
    auto sampled = [&](const UInt& column, const UInt& row)
    { return premultipliedColour(transformedTexel(column, row), leastAlpha); };
    definePieces(sampled);
}

void TransformedPremultipliedSampleKernel::setSampling(const PixelSampling& sampling)
{
    setTransformedPlacement(sampling);
    setPremultipliedTint(sampling.tint);
    leastAlpha = sampling.isOpaque ? 1.f : 0.f;
}
} // namespace eacp::CanvasGPU
