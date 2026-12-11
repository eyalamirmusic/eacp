#pragma once

#include <eacp/Core/Maths/Maths.h>
#include <eacp/SVG/SVG.h>

#include <NanoTest/NanoTest.h>

#include <string>

constexpr auto svgTolerance = 0.001f;

inline bool isNear(float a, float b)
{
    return eacp::Maths::nearlyEqual(a, b, svgTolerance);
}

inline bool isNear(const eacp::Graphics::Point& point, float x, float y)
{
    return isNear(point.x, x) && isNear(point.y, y);
}

inline bool
    isNear(const eacp::Graphics::Rect& rect, float x, float y, float w, float h)
{
    return isNear(rect.x, x) && isNear(rect.y, y) && isNear(rect.w, w)
           && isNear(rect.h, h);
}

// Which is how a curve is compared, rather than against numbers: an ellipse is
// flattened to a polygon pushed half a sagitta outside the real curve, so its
// bounds are the radius and a little, and the little cancels only between two
// shapes built the same way.
inline bool isNear(const eacp::Graphics::Rect& rect,
                   const eacp::Graphics::Rect& other)
{
    return isNear(rect, other.x, other.y, other.w, other.h);
}

inline eacp::SVG::SVGElement documentFrom(const std::string& markup)
{
    return eacp::SVG::parseXML(markup).value_or(eacp::SVG::SVGElement {});
}

// Laid out before anything is asked of it: geometry is built against the
// component's size, so one that was never sized has nothing in it.
inline eacp::OwningPointer<eacp::SVG::SVGComponent> componentFor(
    const std::string& markup, float width = 100.f, float height = 100.f)
{
    auto component = eacp::makeOwned<eacp::SVG::SVGComponent>();

    component->setBounds({0.f, 0.f, width, height});
    component->setDocument(documentFrom(markup));

    return component;
}
