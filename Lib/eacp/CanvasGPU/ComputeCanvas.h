#pragma once

#include <eacp/Canvas/AlphaCanvas.h>

#include <memory>
#include <optional>
#include <string>

namespace eacp::CanvasGPU
{
enum class Backend
{
    // EACP's CPU interpreter for compute kernels.
    executor,

    // GPU::Device::shared().
    device
};

// Draws what Canvas::AlphaCanvas draws, byte for byte, with the general route's
// coverage and every blend done by compute kernels in 32-bit integers; the
// canvas lives in an integer buffer. Flattening and edge stepping stay on the
// CPU (eacp-canvas), and so do the rectangle routes, whose coverage is uploaded.
class ComputeCanvas
{
public:
    // Coordinates on the 2^-20 pixel grid fit an Int only up to this width.
    static constexpr int maxWidth = 2046;

    ComputeCanvas(int width, int height, Backend backend);
    ~ComputeCanvas();

    static bool hasDevice();
    static std::string deviceName();

    void fill(const Canvas::Path& path,
              Canvas::FillRule rule = Canvas::FillRule::nonZero);
    void fillRect(const Canvas::Rect& rect);
    void fillGlyph(const Canvas::Path& outline,
                   const Canvas::GlyphStyle& style,
                   Canvas::Point pen);
    void clip(const Canvas::Path& path,
              Canvas::FillRule rule = Canvas::FillRule::nonZero);
    void save();
    void restore();

    // Reads the canvas back.
    Canvas::Mask getMask() const;

    struct Engine;

private:
    void coverPath(const Canvas::Path& path, Canvas::FillRule rule);
    void cover(const Vector<Canvas::Polygon>& polygons, Canvas::FillRule rule);
    void paint();

    int width;
    int height;
    std::unique_ptr<Engine> engine;
    bool hasClip = false;
    Vector<std::optional<Vector<std::uint32_t>>> savedClips;
};
} // namespace eacp::CanvasGPU
