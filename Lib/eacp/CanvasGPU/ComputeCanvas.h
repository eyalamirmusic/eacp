#pragma once

#include <eacp/Canvas/AlphaCanvas.h>
#include <eacp/Canvas/ColorCanvas.h>
#include <eacp/Canvas/Gradient.h>

#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <string>

namespace eacp::GPU
{
class Frame;
class Texture;
} // namespace eacp::GPU

namespace eacp::CanvasGPU
{
struct GradientDraw;
struct GradientPaint;
struct PreparedGradient;
struct CasterPixels;
struct ImagePlan;
struct ImageQuad;
class MaskPlan;
struct MaskPiece;

// Texels of a texture and the canvas pixel, counted from the top left, that the
// first of them covers.
struct MaskPlacement
{
    int sourceLeft = 0;
    int sourceTop = 0;
    int width = 0;
    int height = 0;
    int left = 0;
    int top = 0;
};

// `opaque` texels are as if their alpha were 1, whatever it holds.
enum class TexelAlpha
{
    straight,
    premultiplied,
    opaque
};

// Texels of a texture stretched over a rectangle of the canvas, both counted from the
// top left. A negative source width or height mirrors. `tint` multiplies every texel,
// alpha included; `mix` then pulls its colour towards mix's own by mix's alpha. Both are
// straight colours whatever `texelAlpha` is. For premultiplied texels a tint alpha above
// 1 counts as 1.
// `transform` maps `destination` to canvas pixels, y pointing down in both. While its
// sides stay along the axes, quarter turns and mirrors included, the image fills whole
// pixels, those whose centres it holds, and may mix in the texels just outside `source`.
// At any other angle its edges are smooth, each pixel by the area covered, and sampling
// stays half a texel within `source`. Without `hasSmoothEdges` it then fills the box
// around it, its outermost texels carried on, for a clip to cut.
struct SampledImage
{
    Canvas::Rect source;
    Canvas::Rect destination;
    Array<float, 4> tint {1.f, 1.f, 1.f, 1.f};
    Array<float, 4> mix {0.f, 0.f, 0.f, 0.f};
    TexelAlpha texelAlpha = TexelAlpha::straight;
    Canvas::Transform transform {};
    bool hasSmoothEdges = true;
};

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
// (and at most ComputeCanvas::largestSlotCount slots), though always enough for the
// clip in use.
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
    int stateReadbacks = 0;

    // Waits for the GPU while drawing, uploads included; those of flush,
    // getMask, getBitmap and statistics are left out.
    int blockingWaits = 0;

    // Submissions left running whose rows' state was gone before the canvas was
    // read, so that their fuel is missing below and was never checked.
    int uncheckedSubmissions = 0;

    // The most fuel granted to one thread, and the most it spent.
    std::int64_t largestGrant = 0;
    std::int64_t largestThreadUsed = 0;

    // The largest bound of one submission (its grants, each with one step of
    // overrun, and its painted pixels), and the most one submission spent.
    std::int64_t largestSubmissionBound = 0;
    std::int64_t largestSubmissionUsed = 0;

    // The longest submission that was waited for, from commit to completion, and
    // what it spent.
    double longestSubmission = 0;
    std::int64_t longestSubmissionUsed = 0;

    // Every submission that was waited for, from commit to completion.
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
    int images = 0;
    int layers = 0;

    // Shapes, gradients, layers and images drawn with a shadow in force.
    int shadows = 0;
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
        std::uint32_t clipWidth = 0;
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

    // A path clipped to, drawn into `box` of a target whose masks cover `frame`,
    // after the clips before it.
    struct ClipStep
    {
        Canvas::Path path;
        Canvas::FillRule rule;
        Canvas::PixelBox box;
        Canvas::PixelBox frame;
        std::shared_ptr<const ClipStep> previous;
    };

    // An open transparency layer: its box of the canvas, the pixels a mask through
    // its clip covers, and the surface that holds the pixels of `stored` from word 0
    // on, row by row (0 when there are none). It is clear outside `ink`.
    // A caster holds one shape in opaque white, for its shadow, and stores the
    // pixels the shape can touch alone.
    struct Layer
    {
        Canvas::PixelBox box;
        Canvas::PixelBox frame;
        Canvas::PixelBox stored {};
        Canvas::PixelBox ink;
        int surface = 0;

        // Whether a caster's shape took a rectangle route.
        bool holdsBox = false;

        // Whether a caster holds masks or texels, which may overlap.
        bool holdsMasks = false;
    };

    // The words of the clip buffer from `first` on that hold a clip's coverage of
    // the pixels in `frame`, row by row, 0 outside `support`.
    struct ClipSlot
    {
        std::int64_t first = 0;
        std::int64_t capacity = 0;
        int uses = 0;
        Canvas::PixelBox frame;
        Canvas::PixelBox support;
    };

    // Draws a shape: through the clip as usual, or for its shadow with the clip's
    // pixel box, moved by whole pixels.
    using DrawShape =
        std::function<void(const Paint& how,
                           const std::optional<Canvas::PixelBox>& shadowedClip,
                           const Canvas::ShadowShift& shift)>;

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
        Canvas::PixelBox frame;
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

    // Saves the clip and draws unclipped on `layer`.
    void pushLayer(const Layer& layer);
    void openLayer(const Canvas::PixelBox& box);
    void storeLayer(Layer& layer, const Canvas::PixelBox& pixels);

    // Closes the last layer and blends it onto the target below through the clip,
    // its shadow in `shadowInk` first.
    void landLayer(double globalAlpha,
                   Canvas::BlendMode mode,
                   const Canvas::Shadow& shadow,
                   const std::optional<Paint>& shadowInk);

    // Has `call` blend the pixels of `box` through the clip, as a layer or as a
    // shading.
    void blendThroughClip(PaintCall& call,
                          double globalAlpha,
                          Canvas::BlendMode mode,
                          const Canvas::PixelBox& box,
                          bool landsAsLayer);
    Canvas::ClipEdges clipEdgesWithin(const Canvas::PixelBox& box) const;

    // Before a paint of `box` of the target.
    void inkTarget(const Canvas::PixelBox& box);

    // A shape and, where `shadowInk` is given, its shadow under it.
    void drawWithShadow(const DrawShape& draw,
                        const Canvas::Shadow& shadow,
                        const Paint& ink,
                        const std::optional<Paint>& shadowInk);
    void castShadow(const Layer& caster,
                    const Canvas::ShadowShift& shift,
                    const Vector<int>& weights,
                    const Canvas::PixelBox& landing,
                    Paint how,
                    bool coverageIsBox);

    // The shadow of the coverage `caster` of the pixels in `casterBox`, through the
    // clip.
    void castMask(const Canvas::Mask& caster,
                  const Canvas::PixelBox& casterBox,
                  const Canvas::Shadow& shadow,
                  const Paint& shadowInk);
    void castPixels(const CasterPixels& caster,
                    const PaintCall& blur,
                    const Canvas::ShadowShift& shift,
                    const Vector<int>& weights,
                    const Canvas::PixelBox& landing,
                    Paint how,
                    bool coverageIsBox,
                    const Vector<std::uint32_t>& casterWords);
    void enqueueCast(const CasterPixels& caster,
                     PaintCall blur,
                     const Canvas::ShadowShift& shift,
                     const Vector<int>& weights,
                     const Canvas::PixelBox& landing,
                     PaintCall paint,
                     const Vector<std::uint32_t>& casterWords);

    std::optional<Canvas::PixelBox> clipPixelBox() const;
    Canvas::PixelBox targetFrame() const;

    Canvas::EdgePieces edgesInTarget(Vector<Canvas::Polygon> polygons) const;
    void drawPath(const Canvas::Path& path,
                  Canvas::FillRule rule,
                  Paint how,
                  const std::optional<Canvas::PixelBox>& shadowedClip = {},
                  const Canvas::ShadowShift& shift = {});
    void drawStroke(const Canvas::Path& path,
                    const Canvas::StrokeStyle& style,
                    const Canvas::Transform& transform,
                    Paint how,
                    const std::optional<Canvas::PixelBox>& shadowedClip = {},
                    const Canvas::ShadowShift& shift = {});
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
    void drawRect(const Canvas::Rect& rect,
                  Paint how,
                  const std::optional<Canvas::PixelBox>& shadowedClip = {},
                  const Canvas::ShadowShift& shift = {});
    void drawGlyph(const Canvas::Path& outline,
                   const Canvas::GlyphStyle& style,
                   Canvas::Point pen,
                   Paint how);
    void drawMasks(const GPU::Texture& texture,
                   const Vector<MaskPlacement>& masks,
                   const Paint& how);
    void drawTexels(const GPU::Texture& texture,
                    const Vector<MaskPlacement>& texels,
                    const Paint& how);
    void drawSampled(const GPU::Texture& texture,
                     const SampledImage& image,
                     const Paint& how);
    void drawSampledQuad(const GPU::Texture& texture,
                         const SampledImage& image,
                         const ImageQuad& quad,
                         const Paint& how);
    void paintSampled(const PaintCall& sample,
                      const Canvas::PixelBox& drawn,
                      const Paint& how);
    // As `clip`, for what then draws in the rows of `area` alone.
    void clipRows(const Canvas::Path& path,
                  Canvas::FillRule rule,
                  const Canvas::PixelBox& area);
    PaintCall imagePaint(const Paint& how, const Canvas::PixelBox& box);
    // The target's part that the clip's box leaves.
    Canvas::PixelBox drawableBox() const;
    void drawPieces(const PaintCall& copy,
                    const Vector<MaskPiece>& pieces,
                    const PaintCall& paint,
                    bool sharesWindows);
    void enqueuePieces(PaintCall copy, MaskPlan& plan, const PaintCall& how);
    unsigned clipRuleFor(bool coverageIsBox) const;
    // Coverage counted from the corner of `box`, its rows from the bottom in
    // [fromRow, toRow) alone.
    void coverEdges(const Canvas::EdgePieces& edges,
                    Canvas::FillRule rule,
                    const Paint& how,
                    const Canvas::PixelBox& box,
                    int fromRow = 0,
                    int toRow = std::numeric_limits<int>::max());
    void coverRect(const Canvas::RectCoverage& coverage,
                   const Paint& how,
                   const Canvas::PixelBox& box,
                   int fromRow = 0,
                   int toRow = std::numeric_limits<int>::max());
    void coverBox(const Canvas::RectCoverage& coverage,
                  Paint how,
                  const Canvas::PixelBox& frame);
    void enqueue(Fill& fill);
    void runAlone(Fill& fill, const PaintCall& paint);
    void paintInParts(const PaintCall& paint, std::int64_t pixelCost = 1);
    void enqueuePixels(const PaintCall& paint);
    PaintCall fillPaintOf(const Fill& fill);
    PaintCall clipPaintOf(const Fill& fill);
    void flush() const;

    // `shadow`: one that casts, or null.
    GradientPaint gradientPaint(double globalAlpha,
                                Canvas::BlendMode mode,
                                const Canvas::Shadow* shadow) const;
    void drawGradient(const GradientDraw& draw);
    void castGradient(const GradientDraw& caster,
                      const Canvas::Shadow& shadow,
                      const Paint& shadowInk);
    void enqueueGradient(const GradientDraw& draw,
                         const TargetPixels& target,
                         const Paint& how);

    // Through the clip; `sampler`, an ImageSampler or a TransformedImageGrid, holds the
    // clip's pixel box as its area. `isWhole` as ImageSampler has it.
    template <typename Sampler>
    void drawImage(Sampler& sampler,
                   bool isWhole,
                   double globalAlpha,
                   Canvas::BlendMode mode);
    void enqueueImage(PaintCall call, ImagePlan& plan);
    Vector<std::uint32_t> readPixels() const;

    // A slot no clip uses, 0 all over `frame`; -1 when only the current clip's can
    // hold it.
    int freeSlot(const Canvas::PixelBox& frame);
    void addSlots(int count, std::int64_t words);
    void setSlotFrame(int slot, const Canvas::PixelBox& frame);
    void spillSaved(int slot);
    void release(int slot);
    std::uint32_t baseOf(int slot) const;
    std::uint32_t widthOf(int slot) const;

    // Makes the current clip's slot cover the target, then has `how` read it.
    void coverTargetWithClip();
    void readClip(Paint& how, bool coverageIsBox);

    int width;
    int height;
    CoverageLimits limits;
    std::unique_ptr<Engine> engine;
    std::unique_ptr<Batch> batch;

    // The clip as Canvas::ClipRegion keeps it: its mask in a slot of the clip
    // buffer, and while every clip has been an axis-aligned box, their
    // intersection. A save shares the slot; a clip under a shared slot writes a
    // free one, so fills under different clips share a batch. The slots grow as
    // needed within CoverageLimits::clipSlotWords; beyond that the oldest saved
    // slot is read back to the CPU.
    bool hasClip = false;
    int clipSlot = -1;
    std::optional<Canvas::Rect> clipRect;
    Canvas::ClipExtent clipExtent;
    Vector<SavedClip> savedClips;

    // A clip paints only its window and the slot's support before it.
    Vector<ClipSlot> slots;
    std::int64_t clipWords = 0;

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

    // Shadows as ColorCanvas casts them. Drawing throws std::length_error where a shadow needs a shape or a layer over more than
    // ComputeCanvas::largestWidth columns or rows.
    void setShadow(Canvas::Point offset,
                   double blur,
                   double red,
                   double green,
                   double blue,
                   double alpha = 1.0);
    void clearShadow();
    bool hasShadow() const { return state.shadow.has_value(); }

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

    // Fills `masks` in order, each texel of an R8Unorm texture the coverage of a
    // pixel, casting one shadow. False, with the canvas as it was, on
    // Backend::executor or for any other texture.
    // The texture is read when the canvas submits: by the end of the next flush or
    // drawInto, or in any call before. Until then keep it, its address and its texels.
    [[nodiscard]] bool fillMasks(const GPU::Texture& texture,
                                 const Vector<MaskPlacement>& masks);

    // Draws `texels` in order, each texel of an RGBA8Unorm or BGRA8Unorm texture, of
    // straight alpha, the colour of a pixel, as drawImage draws an image unscaled, but
    // casting one shadow. Refuses and reads the texture as fillMasks does.
    [[nodiscard]] bool drawTexels(const GPU::Texture& texture,
                                  const Vector<MaskPlacement>& texels);

    // Draws an image as a textured quad: filtered between texels and mip levels, clamped
    // at the texture's edges, on the pixels SampledImage tells. A rectangle, transform or
    // colour that is not finite, an empty destination or a transform with no inverse
    // draws nothing. Otherwise as drawTexels, but for texels of any TexelAlpha.
    [[nodiscard]] bool drawSampled(const GPU::Texture& texture,
                                   const SampledImage& image);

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

    // CGContextSetInterpolationQuality, for drawImage.
    void setInterpolation(Canvas::Interpolation quality);

    // CGContextDrawImage as ColorCanvas draws it. What ColorCanvas refuses is refused,
    // as is an image that takes more than ComputeCanvas::largestPixels words or is
    // reduced along more than ComputeCanvas::largestWidth samples: false, and the
    // canvas is left as it was.
    [[nodiscard]] bool drawImage(const Canvas::ImageView& image,
                                 const Canvas::Rect& destination,
                                 const Canvas::Transform& transform = {});

    // Saves and restores the clip, fill and stroke colours, alpha, blend mode,
    // shadow and interpolation.
    void save();
    void restore();

    // Transparency layers as ColorCanvas draws them. The bitmap leaves out layers
    // still open.
    void beginLayer();
    void beginLayer(const Canvas::Rect& rect);
    void endLayer();

    // Finishes what was drawn so far; blocks until the GPU has.
    void flush() const;

    // Submits what was drawn so far, then draws the canvas in a pass of its own: premultiplied, a canvas
    // pixel to a pixel of the frame from the top left, transparent outside it. Draw
    // on the canvas before the frame opens or within a Frame::Pause.
    void drawInto(GPU::Frame& frame, int sampleCount = 1) const;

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
        std::optional<Canvas::Shadow> shadow;
        Canvas::Interpolation interpolation = Canvas::Interpolation::standard;
    };

    ComputeCanvas::Paint paint(const Ink& ink) const;
    bool castsShadow() const;
    std::optional<ComputeCanvas::Paint> imageShadowInk() const;
    GradientPaint gradientPaint() const;

    // False where the gradient is refused.
    bool drawPrepared(const PreparedGradient& prepared);

    // False where the image is refused.
    bool drawUprightImage(const Canvas::ImageView& image, const Canvas::Rect& rect);
    bool drawTransformedImage(const Canvas::ImageView& image,
                              const Canvas::Rect& destination,
                              const Canvas::Transform& transform);

    // `casterWithin` returns the image's caster for the box whose pixels can cast.
    template <typename CasterWithin>
    void castImageShadow(const CasterWithin& casterWithin);

    // `shape` is callable as a ComputeCanvas::DrawShape.
    template <typename Shape>
    void draw(const Shape& shape, const Ink& ink, bool isFill);
    Canvas::PixelBox layerArea() const;
    void openLayer(const Canvas::PixelBox& box);

    ComputeCanvas canvas;
    State state;
    Vector<State> savedStates;
};
} // namespace eacp::CanvasGPU
