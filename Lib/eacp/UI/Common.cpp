#include "Common.h"

#include <eacp/Core/Platform/Platform.h>

#include <algorithm>

namespace eacp::UI
{
namespace
{
float radiusScaleForSide(float side, float first, float second)
{
    auto wanted = first + second;

    return wanted > side ? side / wanted : 1.f;
}
} // namespace

const char* defaultUIFontFamily()
{
    if constexpr (Platform::isWindows())
        return "Segoe UI";
    else if constexpr (Platform::isLinux() || Platform::isWeb())
        return "DejaVu Sans";
    else if constexpr (Platform::isAndroid())
        return "sans-serif";
    else
        return "Helvetica Neue";
}

bool sameRect(const Rect& a, const Rect& b)
{
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

CornerRadii CornerRadii::all(float radius)
{
    return {radius, radius, radius, radius};
}

BorderWidths BorderWidths::all(float width)
{
    return {width, width, width, width};
}

bool BorderWidths::isEmpty() const
{
    return left <= 0.f && top <= 0.f && right <= 0.f && bottom <= 0.f;
}

bool RoundedRect::isEmpty() const
{
    return rect.w <= 0.f || rect.h <= 0.f;
}

bool RoundedRect::isRounded() const
{
    return !isEmpty()
           && (radii.topLeft > 0.f || radii.topRight > 0.f || radii.bottomRight > 0.f
               || radii.bottomLeft > 0.f);
}

CornerRadii fittedRadii(const RoundedRect& shape)
{
    if (shape.isEmpty())
        return {};

    auto radii = CornerRadii {std::max(0.f, shape.radii.topLeft),
                              std::max(0.f, shape.radii.topRight),
                              std::max(0.f, shape.radii.bottomRight),
                              std::max(0.f, shape.radii.bottomLeft)};

    auto width = shape.rect.w;
    auto height = shape.rect.h;

    auto factor =
        std::min({radiusScaleForSide(width, radii.topLeft, radii.topRight),
                  radiusScaleForSide(width, radii.bottomLeft, radii.bottomRight),
                  radiusScaleForSide(height, radii.topLeft, radii.bottomLeft),
                  radiusScaleForSide(height, radii.topRight, radii.bottomRight)});

    return {radii.topLeft * factor,
            radii.topRight * factor,
            radii.bottomRight * factor,
            radii.bottomLeft * factor};
}

bool contains(const Rect& outer, const Rect& inner)
{
    if (inner.isEmpty())
        return true;

    return inner.left() >= outer.left() && inner.right() <= outer.right()
           && inner.top() >= outer.top() && inner.bottom() <= outer.bottom();
}
} // namespace eacp::UI
