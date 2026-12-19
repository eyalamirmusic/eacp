#pragma once

#include "../Common.h"

namespace eacp::GPUWidgets
{
// x' = a x + c y + tx, y' = b x + d y + ty: SVG's matrix(a b c d e f) order.
struct AffineTransform
{
    static AffineTransform translation(float x, float y);

    static AffineTransform scaling(float x, float y);

    static AffineTransform rotation(float radians);

    static AffineTransform skew(float radiansX, float radiansY);

    static AffineTransform rotationAbout(float radians,
                                         const Graphics::Point& centre);

    // This transform first, then next.
    AffineTransform then(const AffineTransform& next) const;

    // The same transform with centre as its fixed point.
    AffineTransform about(const Graphics::Point& centre) const;

    Graphics::Point apply(const Graphics::Point& point) const;

    // The axis-aligned bounds of the transformed corners.
    Graphics::Rect apply(const Graphics::Rect& rect) const;

    // The square root of the area scale.
    float getScaleFactor() const;

    float getDeterminant() const;

    // The identity when the transform is singular.
    AffineTransform inverted() const;

    bool isIdentity() const;

    // Exact, bitwise comparison.
    bool operator==(const AffineTransform& other) const = default;

    float a = 1.f;
    float b = 0.f;
    float c = 0.f;
    float d = 1.f;
    float tx = 0.f;
    float ty = 0.f;
};
} // namespace eacp::GPUWidgets
