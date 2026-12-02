#include "ClipCoverage.h"

namespace eacp::GPUWidgets
{
namespace
{
using Slot = Array<float, 4>;

// Half the size of a rounded slot that cuts nothing: wider than any surface, and
// small enough that the distance field stays exact in a float.
constexpr auto unclippedHalfSize = 1.0e6f;

bool sameRoundedRect(const ClipRoundedRect& a, const ClipRoundedRect& b)
{
    return a.rect == b.rect && a.topLeft == b.topLeft && a.topRight == b.topRight
           && a.bottomRight == b.bottomRight && a.bottomLeft == b.bottomLeft;
}

bool sameMask(const ClipMaskRegion& a, const ClipMaskRegion& b)
{
    return a.region == b.region && a.uv == b.uv;
}

template <typename T, int Size, typename Same>
bool addToSlots(T (&slots)[Size], const T& item, Same same)
{
    for (auto& slot: slots)
    {
        if (!slot.isEmpty() && same(slot, item))
            return true;
    }

    for (auto& slot: slots)
    {
        if (slot.isEmpty())
        {
            slot = item;
            return true;
        }
    }

    return false;
}

template <typename T, int Size>
int countSlots(const T (&slots)[Size])
{
    auto count = 0;

    for (const auto& slot: slots)
        count += slot.isEmpty() ? 0 : 1;

    return count;
}

Graphics::Rect moved(const Graphics::Rect& rect, Graphics::Point offset)
{
    return {rect.x + offset.x, rect.y + offset.y, rect.w, rect.h};
}

void packRoundedRect(const ClipRoundedRect& rounded, Slot& rect, Slot& radii)
{
    if (rounded.isEmpty())
    {
        rect = Slot {0.f, 0.f, unclippedHalfSize, unclippedHalfSize};
        radii = Slot {0.f, 0.f, 0.f, 0.f};
        return;
    }

    const auto& box = rounded.rect;

    rect = Slot {
        box.x + box.w * 0.5f, box.y + box.h * 0.5f, box.w * 0.5f, box.h * 0.5f};
    radii = Slot {
        rounded.topLeft, rounded.topRight, rounded.bottomRight, rounded.bottomLeft};
}

GPU::Float maskCoverage(const GPU::Float2& position,
                        const GPU::Float4& region,
                        const GPU::Float4& mask,
                        GPU::Uniform<GPU::Texture2D>& atlas)
{
    auto place = (position - region.xy()) * region.zw();

    // Measured from the middle rather than tested against both ends, so the
    // unclipped case -- a region of no size, which lands exactly on zero -- is
    // inside by the same comparison that keeps a real clip's own edges.
    auto fromCentre = abs(place - 0.5f);
    auto inside = step(fromCentre.x(), 0.5f) * step(fromCentre.y(), 0.5f);

    return inside * sample(atlas, mask.xy() + place * mask.zw()).x();
}

GPU::Float roundedCoverage(const GPU::Float2& position,
                           const GPU::Float4& rect,
                           const GPU::Float4& radii,
                           const GPU::Float& pointsPerPixel)
{
    auto distance = roundedBoxDistance(position - rect.xy(), rect.zw(), radii);

    // Half a device pixel each side of the edge, as the fills' own ramp -- the
    // pixel measured off the fragment's derivatives rather than handed in, so
    // every renderer can take a rounded clip without knowing its backing scale.
    return clamp(0.5f - distance / pointsPerPixel, 0.f, 1.f);
}
} // namespace

bool ClipMaskRegion::isEmpty() const
{
    return region.w <= 0.f || region.h <= 0.f;
}

bool ClipRoundedRect::isEmpty() const
{
    return rect.w <= 0.f || rect.h <= 0.f;
}

bool CoverageClip::isEmpty() const
{
    return getMaskCount() == 0 && getRoundedRectCount() == 0;
}

int CoverageClip::getMaskCount() const
{
    return countSlots(masks);
}

int CoverageClip::getRoundedRectCount() const
{
    return countSlots(roundedRects);
}

bool CoverageClip::add(const ClipMaskRegion& mask)
{
    if (mask.isEmpty())
        return true;

    return addToSlots(masks, mask, sameMask);
}

bool CoverageClip::add(const ClipRoundedRect& rounded)
{
    if (rounded.isEmpty())
        return true;

    return addToSlots(roundedRects, rounded, sameRoundedRect);
}

CoverageClip CoverageClip::translated(Graphics::Point offset) const
{
    auto result = *this;

    for (auto& mask: result.masks)
    {
        if (!mask.isEmpty())
            mask.region = moved(mask.region, offset);
    }

    for (auto& rounded: result.roundedRects)
    {
        if (!rounded.isEmpty())
            rounded.rect = moved(rounded.rect, offset);
    }

    return result;
}

bool CoverageClip::operator==(const CoverageClip& other) const
{
    for (auto i = 0; i < maxMasks; ++i)
    {
        if (masks[i].isEmpty() != other.masks[i].isEmpty())
            return false;

        if (!masks[i].isEmpty() && !sameMask(masks[i], other.masks[i]))
            return false;
    }

    for (auto i = 0; i < maxRoundedRects; ++i)
    {
        if (roundedRects[i].isEmpty() != other.roundedRects[i].isEmpty())
            return false;

        if (!roundedRects[i].isEmpty()
            && !sameRoundedRect(roundedRects[i], other.roundedRects[i]))
            return false;
    }

    return true;
}

GPU::Float roundedBoxDistance(const GPU::Float2& local,
                              const GPU::Float2& halfSize,
                              const GPU::Float4& radii)
{
    // Selected rather than branched: right of centre takes a right-hand corner,
    // below it a bottom one.
    auto right = step(0.f, local.x());
    auto below = step(0.f, local.y());
    auto top = mix(radii.x(), radii.y(), right);
    auto bottom = mix(radii.w(), radii.z(), right);
    auto radius = mix(top, bottom, below);

    auto q = abs(local) - (halfSize - float2(radius, radius));

    return length(max(0.f, q)) + min(0.f, max(q.x(), q.y())) - radius;
}

void ClipUniforms::reflect(GPU::ShaderVisitor& visitor)
{
    visitor("clipMaskRegion0", maskRegion0);
    visitor("clipMaskUV0", maskUV0);
    visitor("clipMaskRegion1", maskRegion1);
    visitor("clipMaskUV1", maskUV1);
    visitor("clipRoundedRect0", roundedRect0);
    visitor("clipRoundedRadii0", roundedRadii0);
    visitor("clipRoundedRect1", roundedRect1);
    visitor("clipRoundedRadii1", roundedRadii1);
}

GPU::Float ClipUniforms::coverage(const GPU::Float2& position,
                                  GPU::Uniform<GPU::Texture2D>& atlas)
{
    // One axis of a point's footprint is all an axis-aligned surface has, so
    // the larger of the two is the pixel whichever way the space was mapped.
    auto pointsPerPixel =
        max(max(fwidth(position.x()), fwidth(position.y())), 1.0e-6f);

    return maskCoverage(position, maskRegion0, maskUV0, atlas)
           * maskCoverage(position, maskRegion1, maskUV1, atlas)
           * roundedCoverage(position, roundedRect0, roundedRadii0, pointsPerPixel)
           * roundedCoverage(position, roundedRect1, roundedRadii1, pointsPerPixel);
}

void ClipUniforms::set(const CoverageClip& clip, const Graphics::Rect& opaqueUV)
{
    packClipMask(clip.masks[0], opaqueUV, maskRegion0.value, maskUV0.value);
    packClipMask(clip.masks[1], opaqueUV, maskRegion1.value, maskUV1.value);

    packRoundedRect(clip.roundedRects[0], roundedRect0.value, roundedRadii0.value);
    packRoundedRect(clip.roundedRects[1], roundedRect1.value, roundedRadii1.value);
}

void packClipMask(const ClipMaskRegion& mask,
                  const Graphics::Rect& opaqueUV,
                  Array<float, 4>& region,
                  Array<float, 4>& uv)
{
    if (mask.isEmpty())
    {
        region = Slot {0.f, 0.f, 0.f, 0.f};
        uv = Slot {opaqueUV.x, opaqueUV.y, opaqueUV.w, opaqueUV.h};
        return;
    }

    region = Slot {
        mask.region.x, mask.region.y, 1.f / mask.region.w, 1.f / mask.region.h};

    uv = Slot {mask.uv.x, mask.uv.y, mask.uv.w, mask.uv.h};
}
} // namespace eacp::GPUWidgets
