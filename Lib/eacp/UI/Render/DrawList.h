#pragma once

#include "ClipMask.h"
#include "Gradient.h"
#include "ImageTexture.h"

#include <eacp/GPUWidgets/Path/PathTessellator.h>
#include <eacp/Text/TextRenderer.h>

namespace eacp::UI
{
class Layer;

// The shadow `box` casts, as CSS authors it; never drawn over the box itself.
struct ShadowShape
{
    ShadowShape() = default;

    ShadowShape(const Rect& boxToUse,
                float cornerRadius,
                Point offsetToUse = {},
                float blurRadiusToUse = 0.f,
                float spreadToUse = 0.f,
                bool insetToUse = false);

    ShadowShape(const Rect& boxToUse,
                const CornerRadii& radiiToUse,
                Point offsetToUse = {},
                float blurRadiusToUse = 0.f,
                float spreadToUse = 0.f,
                bool insetToUse = false);

    Rect box;
    CornerRadii radii;
    Point offset;
    float blurRadius = 0.f;
    float spread = 0.f;
    bool inset = false;
};

// In the painting component's own points.
struct ShapeDraw
{
    enum class Kind
    {
        Fill,
        Border,
        Line,
        Mask,
        Shadow
    };

    Kind kind = Kind::Fill;

    // Unused by Kind::Line.
    Rect rect;

    Point from;
    Point to;

    Color colour;
    CornerRadii radii;
    BorderWidths borders;
    float thickness = 0.f;

    // Kind::Shadow, whose `rect` is the box that casts it.
    Point shadowOffset;
    float spread = 0.f;
    float blurRadius = 0.f;
    bool inset = false;

    // Kind::Mask: where in the coverage atlas the mask is.
    Rect maskUV;

    // Maps from this list's own space.
    GradientFill gradient;
};

struct GlyphRun
{
    int first = 0;
    int count = 0;
    Color colour;
};

struct MeshDraw
{
    Vector<GPUWidgets::MeshVertex> vertices;
    Point offset;
    Rect bounds;

    Color colour;
    GradientFill gradient;
};

// The layer's texture and opacity are read at replay.
struct LayerDraw
{
    const Layer* layer = nullptr;
    Rect bounds;
};

struct ImageDraw
{
    ImageRef image;
    Rect bounds;

    // Normalised.
    Rect uv;

    ImageStyle style;

    // Same space as `bounds`; empty when only the clip cuts the image.
    RoundedRect corners;
};

// The clip in force for everything after it.
struct ClipDraw
{
    Rect region;
    ClipMask mask;
};

struct DrawCommand
{
    enum class Kind
    {
        Shapes,
        Glyphs,
        Mesh,
        Layer,
        Images,
        Clip,

        // See Graphics::paintOver.
        Fence
    };

    Kind kind = Kind::Shapes;

    // A range for Shapes and Images; an index for the rest.
    int first = 0;
    int count = 0;
};

// What one paint() produced, in the painting component's own points, for replay.
class DrawList
{
public:
    // Keeps the storage.
    void clear();

    bool isEmpty() const;

    void addShape(const ShapeDraw& shape);

    // Lay glyphs out into glyphStorage(), then close the run with addGlyphRun,
    // `first` being the storage's size before.
    Vector<Text::PlacedGlyph>& glyphStorage();
    void addGlyphRun(int first, const Color& colour);

    void addMesh(const Vector<GPUWidgets::MeshVertex>& mesh,
                 Point offset,
                 const Rect& bounds,
                 const Color& colour,
                 const GradientFill& gradient);

    void addLayer(const Layer& layer, const Rect& bounds);

    void addImage(const ImageDraw& image);

    void addClip(const ClipDraw& clip);
    void addFence();

    const Vector<DrawCommand>& getCommands() const;
    const Vector<ShapeDraw>& getShapes() const;
    const Vector<Text::PlacedGlyph>& getGlyphs() const;
    const Vector<GlyphRun>& getGlyphRuns() const;
    const Vector<MeshDraw>& getMeshes() const;
    const Vector<LayerDraw>& getLayers() const;
    const Vector<ImageDraw>& getImages() const;
    const Vector<ClipDraw>& getClips() const;

private:
    void append(DrawCommand::Kind kind, int first);

    Vector<DrawCommand> commands;

    Vector<ShapeDraw> shapes;
    Vector<Text::PlacedGlyph> glyphs;
    Vector<GlyphRun> glyphRuns;
    Vector<MeshDraw> meshes;
    Vector<LayerDraw> layers;
    Vector<ImageDraw> images;
    Vector<ClipDraw> clips;
};
} // namespace eacp::UI
