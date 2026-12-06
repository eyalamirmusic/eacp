#include "CoverageClip.h"

namespace eacp::GPUWidgets
{
namespace
{
using PackedMaskSlot = Array<float, 4>;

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

void packClipMask(const ClipMaskRegion& mask,
                  const Graphics::Rect& opaqueUV,
                  Array<float, 4>& region,
                  Array<float, 4>& uv)
{
    if (mask.isEmpty())
    {
        region = PackedMaskSlot {0.f, 0.f, 0.f, 0.f};
        uv = PackedMaskSlot {opaqueUV.x, opaqueUV.y, opaqueUV.w, opaqueUV.h};
        return;
    }

    region = PackedMaskSlot {
        mask.region.x, mask.region.y, 1.f / mask.region.w, 1.f / mask.region.h};

    uv = PackedMaskSlot {mask.uv.x, mask.uv.y, mask.uv.w, mask.uv.h};
}
} // namespace eacp::GPUWidgets
