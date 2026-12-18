#pragma once

#include "Common.h"

#include <eacp/GPUWidgets/Path/Path.h>
#include <eacp/Graphics/Primitives/Path.h>

namespace eacp::SVG
{

// Appends to `path`; set a GPUWidgets::Path's flatness before calling.
template <typename PathType>
void parseSVGPathInto(const std::string& d, PathType& path);

extern template void parseSVGPathInto<Graphics::Path>(const std::string&,
                                                      Graphics::Path&);
extern template void parseSVGPathInto<GPUWidgets::Path>(const std::string&,
                                                        GPUWidgets::Path&);

template <typename PathType>
PathType parseSVGPath(const std::string& d)
{
    auto path = PathType();
    parseSVGPathInto(d, path);

    return path;
}

} // namespace eacp::SVG
