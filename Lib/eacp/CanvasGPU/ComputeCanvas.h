#pragma once

#include <eacp/Canvas/AlphaCanvas.h>
#include <eacp/Canvas/ColorCanvas.h>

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

// How much coverage work one submission may hold, in the coverage kernel's
// fuel (CoverageCost): a thread stops after `threadFuel` and resumes in the
// next submission, and the grants of one submission, each with one step of
// overrun, plus one unit per pixel it paints add up to at most
// `submissionFuel`. The rows of one submission share at most `scratchWords`.
struct CoverageLimits
{
    std::int64_t threadFuel = std::int64_t {1} << 16;
    std::int64_t submissionFuel = std::int64_t {1} << 23;
    std::int64_t scratchWords = std::int64_t {1} << 24;
};

// What the submissions of a canvas held and took.
struct CoverageStatistics
{
    int submissions = 0;

    // The most fuel granted to one thread, and the most it spent.
    std::int64_t largestGrant = 0;
    std::int64_t largestThreadUsed = 0;

    // The largest bound of one submission (its grants, each with one step of
    // overrun, and its painted pixels), and the most one submission spent.
    std::int64_t largestSubmissionBound = 0;
    std::int64_t largestSubmissionUsed = 0;

    // The longest submission, from commit to completion, and what it spent.
    double longestSubmission = 0;
    std::int64_t longestSubmissionUsed = 0;

    // Every submission from commit to completion.
    double coverageSeconds = 0;

    // Where a canvas's time went, in seconds: edges flattened, clipped and
    // stepped on the CPU; rows bounded; buffers filled; the GPU time the API
    // reports for the submissions where it does (zero elsewhere); state read
    // back.
    double edgeSeconds = 0;
    double planSeconds = 0;
    double uploadSeconds = 0;
    double gpuSeconds = 0;
    double readbackSeconds = 0;

    // Fills and clips drawn, and paints they took.
    int fills = 0;
    int paints = 0;
};

// Draws what Canvas::AlphaCanvas draws, byte for byte, with the general route's
// coverage and every blend done by compute kernels in 32-bit integers; the
// canvas lives in an integer buffer. Flattening and edge stepping stay on the
// CPU (eacp-canvas), and so do the rectangle routes, whose coverage is uploaded.
// Fills wait in a batch until the batch would exceed one submission's limits,
// or until getMask, save, restore or statistics needs the result.
class ComputeCanvas
{
public:
    // The widest canvas of the first kernel, which kept x in an Int; the random
    // shapes of CanvasComputeTests are made up to it.
    static constexpr int maxWidth = 2046;

    // Pieces hold x in 1/4096 pixel as an int32.
    static constexpr int largestWidth = 524287;

    // Every pixel buffer holds 4 bytes a pixel: at most 256 MiB.
    static constexpr std::int64_t largestPixels = std::int64_t {1} << 26;

    ComputeCanvas(int width,
                  int height,
                  Backend backend,
                  CoverageLimits limits = CoverageLimits {});
    ~ComputeCanvas();

    static bool hasDevice();
    static std::string deviceName();

    void fill(const Canvas::Path& path,
              Canvas::FillRule rule = Canvas::FillRule::nonZero);
    void fillRect(const Canvas::Rect& rect);

    // CGContextStrokePath as Canvas::AlphaCanvas::stroke draws it, by filling
    // the device-space outline. A line at most one pixel wide, which the CPU
    // canvases draw a segment at a time (Canvas::DeviceStroke::contoursApart),
    // is not drawn here: false, and the canvas is left as it was.
    bool stroke(const Canvas::Path& path,
                const Canvas::StrokeStyle& style,
                const Canvas::Transform& transform = {});

    void fillGlyph(const Canvas::Path& outline,
                   const Canvas::GlyphStyle& style,
                   Canvas::Point pen);
    void clip(const Canvas::Path& path,
              Canvas::FillRule rule = Canvas::FillRule::nonZero);
    void save();
    void restore();

    // Reads the canvas back.
    Canvas::Mask getMask() const;

    const CoverageStatistics& statistics() const;

    struct Engine;
    struct Batch;
    struct Fill;

    // How a fill's coverage lands: PaintKernel's mode, clip rule, colour and
    // blend.
    struct Paint
    {
        unsigned mode = 0;
        unsigned clipRule = 0;
        std::uint32_t color = 0;
        unsigned blend = 0;

        // Whether it paints the target, rather than the clip.
        bool paints() const;
    };

private:
    friend class ComputeColorCanvas;

    struct SavedClip
    {
        std::optional<Vector<std::uint32_t>> words;
        std::optional<Canvas::Rect> rect;
    };

    void drawPath(const Canvas::Path& path, Canvas::FillRule rule, Paint how);
    bool drawStroke(const Canvas::Path& path,
                    const Canvas::StrokeStyle& style,
                    const Canvas::Transform& transform,
                    Paint how);
    void drawRect(const Canvas::Rect& rect, Paint how);
    void drawGlyph(const Canvas::Path& outline,
                   const Canvas::GlyphStyle& style,
                   Canvas::Point pen,
                   Paint how);
    unsigned clipRuleFor(bool coverageIsBox) const;
    void coverEdges(const Canvas::EdgePieces& edges,
                    Canvas::FillRule rule,
                    const Paint& how);
    void coverMask(const Canvas::Mask& coverage, const Paint& how);
    void enqueue(Fill& fill);
    void runAlone(Fill& fill);
    void flush() const;
    Vector<std::uint32_t> readPixels() const;

    int width;
    int height;
    CoverageLimits limits;
    std::unique_ptr<Engine> engine;
    std::unique_ptr<Batch> batch;

    // The clip as Canvas::ClipRegion keeps it: its mask in the clip buffer, and
    // while every clip has been an axis-aligned box, their intersection.
    bool hasClip = false;
    std::optional<Canvas::Rect> clipRect;
    Vector<SavedClip> savedClips;
    mutable CoverageStatistics stats;
};

// Draws what Canvas::ColorCanvas draws, byte for byte, on the same coverage,
// windows and batches as ComputeCanvas: one premultiplied RGBA pixel per
// uint, red in the low byte. The fill colour converts once per fill on the
// CPU (Canvas::premultiply); the blends are integer kernels.
class ComputeColorCanvas
{
public:
    ComputeColorCanvas(int width,
                       int height,
                       Backend backend,
                       CoverageLimits limits = CoverageLimits {});

    void setFillColor(double red, double green, double blue, double alpha = 1.0);
    void setStrokeColor(double red, double green, double blue, double alpha = 1.0);
    void setAlpha(double alpha);
    void setBlendMode(Canvas::BlendMode mode);

    void fill(const Canvas::Path& path,
              Canvas::FillRule rule = Canvas::FillRule::nonZero);
    void fillRect(const Canvas::Rect& rect);

    // In the stroke colour, as ComputeCanvas::stroke draws it: false for a
    // line drawn a segment at a time, which is not drawn.
    bool stroke(const Canvas::Path& path,
                const Canvas::StrokeStyle& style,
                const Canvas::Transform& transform = {});

    void fillGlyph(const Canvas::Path& outline,
                   const Canvas::GlyphStyle& style,
                   Canvas::Point pen);
    void clip(const Canvas::Path& path,
              Canvas::FillRule rule = Canvas::FillRule::nonZero);

    // Saves and restores the clip, fill and stroke colours, alpha and blend
    // mode.
    void save();
    void restore();

    // Reads the canvas back.
    Canvas::ColorBitmap getBitmap() const;

    const CoverageStatistics& statistics() const;

private:
    struct Ink
    {
        double red = 0.0;
        double green = 0.0;
        double blue = 0.0;
        double alpha = 1.0;
    };

    struct State
    {
        Ink fill;
        Ink stroke;
        double globalAlpha = 1.0;
        Canvas::BlendMode mode = Canvas::BlendMode::normal;
    };

    ComputeCanvas::Paint paint(const Ink& ink) const;

    ComputeCanvas canvas;
    State state;
    Vector<State> savedStates;
};
} // namespace eacp::CanvasGPU
