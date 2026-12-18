#pragma once

#include "Common.h"
#include "SVGElement.h"

#include <eacp/GPUWidgets/Path/AffineTransform.h>

namespace eacp::SVG
{

struct ColorResult
{
    Graphics::Color color;
    bool isNone = false;
};

ColorResult parseColor(const std::string& value);

// Angles are in degrees.
GPUWidgets::AffineTransform parseTransformMatrix(const std::string& value);

// Defaults to xMidYMid meet: uniform and centred.
struct PreserveAspectRatio
{
    enum class Align
    {
        Min,
        Mid,
        Max
    };

    // False for preserveAspectRatio="none".
    bool uniform = true;

    Align x = Align::Mid;
    Align y = Align::Mid;

    bool slice = false;
};

PreserveAspectRatio parsePreserveAspectRatio(const std::string& value);

GPUWidgets::AffineTransform viewBoxTransform(const Graphics::Rect& viewBox,
                                             const Graphics::Rect& viewport,
                                             const PreserveAspectRatio& fit);

// Diagonal is for lengths with no axis (radius, stroke width): diagonal / sqrt 2.
enum class LengthAxis
{
    Horizontal,
    Vertical,
    Diagonal
};

// The nearest viewport, in user units: what percentages are fractions of.
struct Viewport
{
    float width = 0.f;
    float height = 0.f;

    float across(LengthAxis axis) const;

    bool operator==(const Viewport& other) const = default;
};

// A number or a percentage of the viewport; any other unit suffix is ignored.
float parseLength(const std::string& value,
                  const Viewport& viewport,
                  LengthAxis axis,
                  float fallback = 0.f);

float lengthAttr(const SVGElement& element,
                 const std::string& name,
                 const Viewport& viewport,
                 LengthAxis axis,
                 float fallback = 0.f);

// False for an empty value or a percentage.
bool namesAnIntrinsicLength(const std::string& value);

// A style="..." attribute's declarations, by property name.
std::unordered_map<std::string, std::string>
    parseStyleDeclarations(const std::string& value);

// A style="..." declaration wins over the attribute of the same name.
struct PropertyReader
{
    explicit PropertyReader(const SVGElement& elementToUse);

    std::string operator()(const std::string& name) const;

    const SVGElement& element;
    std::unordered_map<std::string, std::string> declarations;
};

Vector<float> parseNumberList(const std::string& value);

Vector<Graphics::Point> parsePointList(const std::string& value);

// The id in `url(#id)`, or empty for a plain colour.
std::string parsePaintReference(const std::string& value);

// The id from href or xlink:href; empty when it names another document.
std::string hrefId(const SVGElement& element);

} // namespace eacp::SVG
