#pragma once

#include "Common.h"

namespace eacp::SVG
{

struct SVGElement
{
    std::string attr(const std::string& name,
                     const std::string& fallback = "") const;

    float numAttr(const std::string& name, float fallback = 0.f) const;

    std::string tag;
    std::unordered_map<std::string, std::string> attributes;
    Vector<SVGElement> children;
    std::string textContent;
};

using ElementsById = std::unordered_map<std::string, const SVGElement*>;

// Pointers into `element`, which must outlive `byId`; the first of a repeated id
// wins.
void collectIds(const SVGElement& element, ElementsById& byId);

} // namespace eacp::SVG
