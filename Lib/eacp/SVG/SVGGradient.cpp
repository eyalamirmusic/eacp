#include "SVGGradient.h"

#include "NumberReader.h"
#include "SVGAttributes.h"

#include <cmath>

namespace eacp::SVG
{
namespace
{
constexpr int maxReferenceDepth = 8;

const SVGElement* findById(const ElementsById& byId, const std::string& id)
{
    if (id.empty())
        return nullptr;

    auto found = byId.find(id);

    return found != byId.end() ? found->second : nullptr;
}

std::string inheritedAttribute(const SVGElement& gradient,
                               const ElementsById& byId,
                               const std::string& name)
{
    auto* element = &gradient;

    for (auto step = 0; step < maxReferenceDepth && element != nullptr; ++step)
    {
        auto value = element->attr(name);

        if (!value.empty())
            return value;

        element = findById(byId, hrefId(*element));
    }

    return {};
}

Vector<UI::GradientStop> inheritedStops(const SVGElement& gradient,
                                        const ElementsById& byId)
{
    auto* element = &gradient;

    for (auto step = 0; step < maxReferenceDepth && element != nullptr; ++step)
    {
        auto stops = parseGradientStops(*element);

        if (!stops.empty())
            return stops;

        element = findById(byId, hrefId(*element));
    }

    return {};
}
} // namespace

UI::GradientSpread parseSpreadMethod(const std::string& value)
{
    if (Strings::equalsCaseInsensitive(value, "reflect"))
        return UI::GradientSpread::Reflect;

    if (Strings::equalsCaseInsensitive(value, "repeat"))
        return UI::GradientSpread::Repeat;

    return UI::GradientSpread::Pad;
}

Vector<UI::GradientStop> parseGradientStops(const SVGElement& gradient)
{
    auto stops = Vector<UI::GradientStop> {};

    for (const auto& child: gradient.children)
    {
        if (child.tag != "stop")
            continue;

        auto declarations = parseStyleDeclarations(child.attr("style"));

        auto read = [&](const std::string& name)
        {
            auto found = declarations.find(name);

            return found != declarations.end() ? found->second : child.attr(name);
        };

        auto stop = UI::GradientStop {};

        auto offset = child.attr("offset", "0");

        stop.position = parseNumberOr(offset, 0.f);

        if (!offset.empty() && offset.back() == '%')
            stop.position *= 0.01f;

        auto colour = parseColor(read("stop-color"));

        stop.color = colour.isNone ? Graphics::Color::black() : colour.color;

        auto opacity = read("stop-opacity");

        if (!opacity.empty())
            stop.color =
                stop.color.withAlpha(stop.color.a * parseNumberOr(opacity, 1.f));

        stops.add(stop);
    }

    return stops;
}

UI::Gradient resolveGradient(const std::string& id,
                             const ElementsById& byId,
                             const Graphics::Rect& objectBounds,
                             const Graphics::Rect& viewport,
                             const GPUWidgets::AffineTransform& transform)
{
    auto* element = findById(byId, id);

    if (element == nullptr)
        return {};

    auto radial = element->tag == "radialGradient";

    if (!radial && element->tag != "linearGradient")
        return {};

    auto gradient = UI::Gradient {};
    gradient.kind = radial ? UI::Gradient::Kind::Radial : UI::Gradient::Kind::Linear;
    gradient.stops = inheritedStops(*element, byId);

    if (gradient.stops.empty())
        return {};

    gradient.spread =
        parseSpreadMethod(inheritedAttribute(*element, byId, "spreadMethod"));

    auto boundingBoxUnits =
        inheritedAttribute(*element, byId, "gradientUnits") != "userSpaceOnUse";

    auto acrossX = boundingBoxUnits ? 1.f : viewport.w;
    auto acrossY = boundingBoxUnits ? 1.f : viewport.h;
    auto diagonal =
        boundingBoxUnits
            ? 1.f
            : std::sqrt((viewport.w * viewport.w + viewport.h * viewport.h) * 0.5f);

    auto number = [&](const std::string& name, float defaultFraction, float across)
    {
        auto value = inheritedAttribute(*element, byId, name);

        if (value.empty())
            return defaultFraction * across;

        auto parsed = parseNumberOr(value, defaultFraction * across);

        return value.back() == '%' ? parsed * 0.01f * across : parsed;
    };

    if (radial)
    {
        gradient.start = {number("cx", 0.5f, acrossX), number("cy", 0.5f, acrossY)};
        gradient.radius = number("r", 0.5f, diagonal);
    }
    else
    {
        gradient.start = {number("x1", 0.f, acrossX), number("y1", 0.f, acrossY)};
        gradient.end = {number("x2", 1.f, acrossX), number("y2", 0.f, acrossY)};
    }

    auto gradientTransform = inheritedAttribute(*element, byId, "gradientTransform");

    if (!gradientTransform.empty())
        gradient.transform = parseTransformMatrix(gradientTransform);

    if (boundingBoxUnits)
        gradient.transform =
            gradient.transform.then(GPUWidgets::AffineTransform {objectBounds.w,
                                                                 0.f,
                                                                 0.f,
                                                                 objectBounds.h,
                                                                 objectBounds.x,
                                                                 objectBounds.y});

    gradient.transform = gradient.transform.then(transform);

    return gradient;
}
} // namespace eacp::SVG
