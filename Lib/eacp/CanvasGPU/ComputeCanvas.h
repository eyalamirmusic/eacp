#pragma once

#include <eacp/Canvas/AlphaCanvas.h>
#include <eacp/Canvas/ColorCanvas.h>
#include <eacp/Canvas/Gradient.h>

#include <limits>
#include <memory>
#include <optional>
#include <string>

namespace eacp::CanvasGPU
{
struct GradientDraw;
struct GradientPaint;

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
// Clip slots, one word a pixel each, take at most `clipSlotWords` words in all
// (and at most ComputeCanvas::largestSlotCount slots), though always one.
// A thin stroke's per-pixel item costs `hairlineItemCost` units of
// submissionFuel; its window's words (four a pixel) take at most
// `hairlineWords` at a time, a taller window being drawn in bands of rows.
struct CoverageLimits
{
    std::int64_t threadFuel = std::int64_t {1} << 16;
    std::int64_t submissionFuel = std::int64_t {1} << 23;
    std::int64_t scratchWords = std::int64_t {1} << 24;
    std::int64_t clipSlotWords = std::int64_t {1} << 24;
    std::int64_t hairlineWords = std::int64_t {1} << 24;
    std::int64_t hairlineItemCost = 16;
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

    // The clip slots the GPU held, and saved clips read back to the CPU when
    // they ran out.
    int clipSlots = 1;
    int clipSpills = 0;

    int gradients = 0;
    int layers = 0;
};

// Draws what Canvas::AlphaCanvas draws, byte for byte, with the general route's
// coverage and every blend done by compute kernels in 32-bit integers; the
// canvas lives in an integer buffer. Flattening and edge stepping stay on the
// CPU (eacp-canvas), and so do the rectangle routes, whose coverage is uploaded.
// Fills wait in a batch until the batch would exceed one submission's limits,
// or until getMask or statistics needs the result.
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

    // The most clip slots a canvas keeps on the GPU.
    static constexpr int largestSlotCount = 64;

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

    // CGContextStrokePath as Canvas::AlphaCanvas::stroke draws it: by filling
    // the device-space outline, or for a line at most one pixel wide
    // (Canvas::DeviceStroke::thin) a pixel column at a time, its curves' ribbons
    // filled and added.
    void stroke(const Canvas::Path& path,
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
    struct PaintCall;
    struct TargetPixels;

    // How a fill's coverage lands: PaintKernel's mode, clip rule, colour and
    // blend, the clip slots it reads and writes (in words), and for a thin
    // stroke its window's words and width table.
    struct Paint
    {
        unsigned mode = 0;
        unsigned clipRule = 0;
        std::uint32_t color = 0;
        unsigned blend = 0;
        std::uint32_t clipBase = 0;
        std::uint32_t sourceClipBase = 0;
        unsigned resolveSums = 0;
        std::uint32_t sumsBase = 0;
        int sumsLeft = 0;
        int sumsTop = 0;
        int sumsWidth = 0;
        int sumsRows = 0;
        std::uint32_t tableBase = 0;

        // Whether it lands on its window alone, rather than on the clip.
        bool paints() const;
    };

private:
    friend class ComputeColorCanvas;

    // A path clipped to, drawn into `box`, after the clips before it.
    struct ClipStep
    {
        Canvas::Path path;
        Canvas::FillRule rule;
        Canvas::PixelBox box;
        std::shared_ptr<const ClipStep> previous;
    };

    // An open transparency layer: its box of the canvas, and the surface that holds
    // the box's pixels from word 0 on, row by row (0 when the box is empty).
    struct Layer
    {
        Canvas::PixelBox box;
        int surface = 0;
    };

    // Surface 0 is the canvas; the others are reused from layer to layer.
    struct Surface
    {
        std::int64_t words = 0;
        bool isFree = true;
    };

    // A saved clip: none, a slot of the clip buffer, or (spilled when the slots
    // ran out) its words on the CPU.
    struct SavedClip
    {
        bool hasClip = false;
        int slot = -1;
        std::optional<Vector<std::uint32_t>> words;
        std::optional<Canvas::Rect> rect;
        Canvas::ClipExtent extent;
        std::shared_ptr<const ClipStep> steps;
    };

    Canvas::PixelBox canvasBox() const;
    Canvas::PixelBox targetBox() const;
    Canvas::BitmapPlace getPlace() const;
    TargetPixels targetPixels() const;
    static TargetPixels pixelsOf(const Layer& layer);
    int takeSurface(std::int64_t words);

    // Saves the clip and draws unclipped on a clear layer over `box`.
    void openLayer(const Canvas::PixelBox& box);

    // Closes the last layer and blends it onto the target below through the clip.
    void landLayer(double globalAlpha, Canvas::BlendMode mode);
    Canvas::ClipEdges clipEdgesWithin(const Canvas::PixelBox& box) const;

    Canvas::EdgePieces edgesInTarget(Vector<Canvas::Polygon> polygons) const;
    void drawPath(const Canvas::Path& path, Canvas::FillRule rule, Paint how);
    void drawStroke(const Canvas::Path& path,
                    const Canvas::StrokeStyle& style,
                    const Canvas::Transform& transform,
                    Paint how);
    struct ThinRibbon;

    void drawThin(const Canvas::DeviceStroke& stroke, Paint how);
    void drawThinBand(const Vector<ThinRibbon>& ribbons,
                      const Canvas::HairlineStroke& hairlines,
                      Paint how,
                      int left,
                      int top,
                      int columns,
                      int rows);
    void enqueueHairline(PaintCall call, const Vector<std::uint32_t>& block);
    void enqueueResolve(PaintCall paint, const Vector<std::uint32_t>& table);
    void drawRect(const Canvas::Rect& rect, Paint how);
    void drawGlyph(const Canvas::Path& outline,
                   const Canvas::GlyphStyle& style,
                   Canvas::Point pen,
                   Paint how);
    unsigned clipRuleFor(bool coverageIsBox) const;
    // Coverage counted from the corner of `box`, its rows from the bottom in
    // [fromRow, toRow) alone.
    void coverEdges(const Canvas::EdgePieces& edges,
                    Canvas::FillRule rule,
                    const Paint& how,
                    const Canvas::PixelBox& box,
                    int fromRow = 0,
                    int toRow = std::numeric_limits<int>::max());
    void coverMask(const Canvas::MaskWindow& window,
                   const Paint& how,
                   const Canvas::PixelBox& box,
                   int fromRow = 0,
                   int toRow = std::numeric_limits<int>::max());
    void enqueue(Fill& fill);
    void runAlone(Fill& fill, const PaintCall& paint);
    void paintInParts(const PaintCall& paint);
    void enqueuePixels(const PaintCall& paint);
    PaintCall fillPaintOf(const Fill& fill) const;
    PaintCall clipPaintOf(const Fill& fill);
    void flush() const;
    GradientPaint gradientPaint(double globalAlpha, Canvas::BlendMode mode) const;
    void drawGradient(const GradientDraw& draw);
    Vector<std::uint32_t> readPixels() const;
    int freeSlot();
    void spillSaved(int slot);
    void release(int slot);
    std::uint32_t baseOf(int slot) const;

    int width;
    int height;
    CoverageLimits limits;
    std::unique_ptr<Engine> engine;
    std::unique_ptr<Batch> batch;

    // The clip as Canvas::ClipRegion keeps it: its mask in a slot of the clip
    // buffer, and while every clip has been an axis-aligned box, their
    // intersection. A save shares the slot; a clip under a shared slot writes a
    // free one, so fills under different clips share a batch. The slots grow as
    // needed up to maxSlots (CoverageLimits::clipSlotWords); beyond that the
    // oldest saved slot is read back to the CPU.
    bool hasClip = false;
    int clipSlot = -1;
    std::optional<Canvas::Rect> clipRect;
    Canvas::ClipExtent clipExtent;
    Vector<SavedClip> savedClips;
    Vector<int> slotUses;
    int maxSlots = 1;

    // Per slot, the pixels outside which it holds zero: a clip paints only its
    // window and what the slot held before.
    Vector<Canvas::PixelBox> slotSupport;

    std::shared_ptr<const ClipStep> clipSteps;
    Vector<Layer> layers;
    Vector<Surface> surfaces;

    // Thin strokes' window words: those the engine holds, all zero between
    // strokes, and those handed out since the last submission, kept while a
    // stroke's words wait for its resolve.
    std::int64_t sumsCapacity = 0;
    mutable std::int64_t sumsUsed = 0;
    bool thinPending = false;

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

    // In the stroke colour, as ComputeCanvas::stroke draws it.
    void stroke(const Canvas::Path& path,
                const Canvas::StrokeStyle& style,
                const Canvas::Transform& transform = {});

    void fillGlyph(const Canvas::Path& outline,
                   const Canvas::GlyphStyle& style,
                   Canvas::Point pen);

    // CGContextDrawLinearGradient and CGContextDrawRadialGradient as
    // ColorCanvas draws them. A refused gradient (GradientKernels.h,
    // PreparedGradient::unsupported) is not drawn: false, and the canvas is
    // left as it was.
    bool drawLinearGradient(const Vector<Canvas::GradientStop>& stops,
                            Canvas::Point start,
                            Canvas::Point end,
                            Canvas::GradientExtent extent,
                            const Canvas::Transform& transform = {});
    bool drawRadialGradient(const Vector<Canvas::GradientStop>& stops,
                            Canvas::Point startCentre,
                            double startRadius,
                            Canvas::Point endCentre,
                            double endRadius,
                            Canvas::GradientExtent extent,
                            const Canvas::Transform& transform = {});

    void clip(const Canvas::Path& path,
              Canvas::FillRule rule = Canvas::FillRule::nonZero);

    // Saves and restores the clip, fill and stroke colours, alpha and blend
    // mode.
    void save();
    void restore();

    // Transparency layers as ColorCanvas draws them. The bitmap leaves out layers
    // still open.
    void beginLayer();
    void beginLayer(const Canvas::Rect& rect);
    void endLayer();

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
    Canvas::PixelBox layerArea() const;
    void openLayer(const Canvas::PixelBox& box);

    ComputeCanvas canvas;
    State state;
    Vector<State> savedStates;
};
} // namespace eacp::CanvasGPU
