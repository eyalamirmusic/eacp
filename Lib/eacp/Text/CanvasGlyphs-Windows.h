#pragma once

#include "CanvasGlyphs.h"

#include <eacp/Core/Utils/WinInclude.h>

#include <dwrite_3.h>
#include <wrl/client.h>

#include <cstdint>
#include <map>
#include <string>
#include <utility>

namespace eacp::Text::WindowsText
{
struct WindowsCanvasFace
{
    IDWriteFontFace* face = nullptr;
    float pixelSize = 0.f;
};

// A face, and the family and collection a text layout finds it by.
struct WindowsLayoutFace
{
    Microsoft::WRL::ComPtr<IDWriteFontFace> face;
    Microsoft::WRL::ComPtr<IDWriteFontCollection> collection;
    std::wstring family;
};

// The source itself when its font has no optical size axis.
WindowsLayoutFace windowsAtOpticalSize(const WindowsLayoutFace& source,
                                       float pointSize);

FontMetrics windowsCanvasMetricsOf(const WindowsCanvasFace& face,
                                   const FontMetrics& platform);

// Draws mask glyphs with eacp-canvas from DirectWrite's outlines.
class WindowsCanvasGlyphs
{
public:
    // False, with nothing drawn, when the font is a colour one or the glyph has
    // no outline.
    bool draw(GlyphBitmap& bitmap,
              const WindowsCanvasFace& face,
              std::uint16_t glyph,
              const RasterRequest& request);

private:
    struct StyledFace
    {
        Microsoft::WRL::ComPtr<IDWriteFontFace> face;

        // The face without DirectWrite's bold and oblique, or the face itself
        // when those cannot be removed.
        Microsoft::WRL::ComPtr<IDWriteFontFace> outlines;

        bool isColour = false;
        SyntheticStyles synthetic;
        Canvas::GlyphStyle style;
    };

    const StyledFace& styledFaceOf(const WindowsCanvasFace& face);

    std::map<std::pair<IDWriteFontFace*, float>, StyledFace> styledFaces;
};
} // namespace eacp::Text::WindowsText
