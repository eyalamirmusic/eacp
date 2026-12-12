#include "AffineTransform.h"

#include <algorithm>
#include <cmath>

namespace eacp::GPUWidgets
{
AffineTransform AffineTransform::translation(float x, float y)
{
    return {1.f, 0.f, 0.f, 1.f, x, y};
}

AffineTransform AffineTransform::scaling(float x, float y)
{
    return {x, 0.f, 0.f, y, 0.f, 0.f};
}

AffineTransform AffineTransform::rotation(float radians)
{
    auto cosine = std::cos(radians);
    auto sine = std::sin(radians);

    return {cosine, sine, -sine, cosine, 0.f, 0.f};
}

AffineTransform AffineTransform::skew(float radiansX, float radiansY)
{
    return {1.f, std::tan(radiansY), std::tan(radiansX), 1.f, 0.f, 0.f};
}

AffineTransform AffineTransform::rotationAbout(float radians,
                                               const Graphics::Point& centre)
{
    return rotation(radians).about(centre);
}

AffineTransform AffineTransform::about(const Graphics::Point& centre) const
{
    return translation(-centre.x, -centre.y)
        .then(*this)
        .then(translation(centre.x, centre.y));
}

AffineTransform AffineTransform::then(const AffineTransform& next) const
{
    return {next.a * a + next.c * b,
            next.b * a + next.d * b,
            next.a * c + next.c * d,
            next.b * c + next.d * d,
            next.a * tx + next.c * ty + next.tx,
            next.b * tx + next.d * ty + next.ty};
}

Graphics::Point AffineTransform::apply(const Graphics::Point& point) const
{
    return {a * point.x + c * point.y + tx, b * point.x + d * point.y + ty};
}

Graphics::Rect AffineTransform::apply(const Graphics::Rect& rect) const
{
    auto topLeft = apply({rect.x, rect.y});
    auto topRight = apply({rect.right(), rect.y});
    auto bottomLeft = apply({rect.x, rect.bottom()});
    auto bottomRight = apply({rect.right(), rect.bottom()});

    auto left = std::min(std::min(topLeft.x, topRight.x),
                         std::min(bottomLeft.x, bottomRight.x));
    auto right = std::max(std::max(topLeft.x, topRight.x),
                          std::max(bottomLeft.x, bottomRight.x));
    auto top = std::min(std::min(topLeft.y, topRight.y),
                        std::min(bottomLeft.y, bottomRight.y));
    auto bottom = std::max(std::max(topLeft.y, topRight.y),
                           std::max(bottomLeft.y, bottomRight.y));

    return {left, top, right - left, bottom - top};
}

float AffineTransform::getScaleFactor() const
{
    return std::sqrt(std::abs(a * d - b * c));
}

float AffineTransform::getDeterminant() const
{
    return a * d - b * c;
}

bool AffineTransform::isIdentity() const
{
    return a == 1.f && b == 0.f && c == 0.f && d == 1.f && tx == 0.f && ty == 0.f;
}

AffineTransform AffineTransform::inverted() const
{
    auto determinant = getDeterminant();

    if (std::abs(determinant) < 1e-12f)
        return {};

    auto inverseA = d / determinant;
    auto inverseB = -b / determinant;
    auto inverseC = -c / determinant;
    auto inverseD = a / determinant;

    return {inverseA,
            inverseB,
            inverseC,
            inverseD,
            -(inverseA * tx + inverseC * ty),
            -(inverseB * tx + inverseD * ty)};
}
} // namespace eacp::GPUWidgets
