#pragma once

#include "../Common.h"
#include "Gradient.h"

namespace eacp::UI
{
struct ShadowShape;

// One shape. Everything that varies from shape to shape lives here, so a run of
// them is a single instanced draw rather than a draw apiece.
//
// Laid out as eleven groups of four floats, which is what lets a retained draw
// read one straight out of a storage buffer with read4 instead of as attributes:
// see ShapeBatch::retain.
struct ShapeInstance
{
    // The destination parallelogram, already grown by the antialiasing margin:
    // where the box's top-left lands, and where its two axes go from there. A
    // parallelogram rather than a rect so one primitive covers both axis-aligned
    // boxes and arbitrarily oriented ones, which is what a line of any angle is.
    float origin[2];
    float edgeX[2];
    float edgeY[2];

    // Half the box's *undrawn* size, in points -- what the distance field is
    // measured against -- and half the grown size the quad actually spans. The
    // two differ by the margin, which is what gives the edge somewhere to fade.
    float halfSize[2];
    float halfExtent[2];

    // The slot of the batch's transform buffer this shape is placed through,
    // then the smallest size it is drawn at on the screen, in view points, 0
    // for none. Slot 0 is the identity, which is every immediate shape's; a
    // retained one takes the slot of the entry that recorded it. See
    // ShapeBuilder::setMinimumSize.
    float space[2];

    float color[4];

    // The radius of each corner in points, clockwise from the top-left as
    // CornerRadii lists them, already fitted to the box. The field takes the
    // one of whichever quarter of the box the fragment is in, so a box rounded
    // unevenly is the same primitive as one rounded evenly.
    float radii[4];

    // A border's width on each side in points -- left, top, right, bottom, as
    // BorderWidths lists them. The ring is the box less the box inset by these,
    // so a uniform border is four equal numbers rather than a case of its own.
    float borders[4];

    // The four of the affine that takes a fragment into the gradient's own
    // space, its translation living in the first two of the next field. See
    // GradientFill for why a whole matrix and not an axis.
    float gradient[4];

    // That translation, then the row of the ramp texture this shape's colours
    // were baked into, then the spread mode. See GradientRamps: every gradient
    // in the interface is a row of one texture, so a gradient-filled shape joins
    // the same instanced draw as a flat one.
    float gradientRamp[4];

    // The rect of the coverage atlas this shape's own coverage is multiplied
    // by, as u, v, width, height. A vector path is a box masked by the coverage
    // a kernel computed for it; everything else carries ShapeBuilder's unmasked
    // sentinel, which the vertex stage swaps for the atlas's opaque texel. The
    // texel moves whenever the atlas is resized, so a shape kept from frame to
    // frame must not have it baked in.
    float mask[4];

    // How wide this shape's edge ramp is -- one over twice the blur radius --
    // and whether it has one at all. A shadow is this same distance field read
    // through a ramp as wide as its blur instead of one as wide as a pixel, so
    // it is two numbers on the instance rather than a pipeline of its own.
    //
    // Then whether this is a border at all, and which kind of gradient fills
    // the shape, 0 for none. The border flag is one the CPU already knows
    // rather than something the shader rederives from the widths: comparing
    // floats against zero per fragment to answer a question settled per shape
    // is work.
    float flags[4];

    // Where the box that cast this shadow sits inside it -- its centre against
    // this one's, and how much larger it is on every side -- and whether the
    // shadow falls inside that box rather than outside it. The shadow is not
    // drawn where the box is, which is what CSS means by casting a shadow as
    // though the box were opaque.
    float caster[4];
};

static_assert(sizeof(ShapeInstance) == 11 * 4 * sizeof(float));

// Turns rects, outlines, lines, shadows and masked rects into ShapeInstances,
// appended to whichever list it was given. ShapeBatch queues through one of
// these into the frame's list, or into a retained entry's while one is being
// recorded; anything else that keeps its own instances can build them the same
// way.
class ShapeBuilder
{
public:
    explicit ShapeBuilder(Vector<ShapeInstance>& targetToUse,
                          int transformSlotToUse = 0,
                          float minimumSizeToUse = 0.f);

    // The smallest a rect, outline or line built from here on is drawn on the
    // screen, in view points along each of its own axes: the vertex stage
    // grows one the view and its placement shrink below this about its
    // centre, its corners and borders with it, so a far zoom never loses it.
    // 0, the default, draws everything at its true size. Shadows and masks
    // are never grown.
    void setMinimumSize(float pointsOnScreen);

    void fillRect(const Rect& rect,
                  const Color& color,
                  float cornerRadius = 0.f,
                  const GradientFill& gradient = {});

    void fillRect(const Rect& rect,
                  const Color& color,
                  const CornerRadii& radii,
                  const GradientFill& gradient = {});

    void drawRect(const Rect& rect,
                  const Color& color,
                  float thickness = 1.f,
                  float cornerRadius = 0.f,
                  const GradientFill& gradient = {});

    void drawRect(const Rect& rect,
                  const Color& color,
                  const BorderWidths& widths,
                  const CornerRadii& radii = {},
                  const GradientFill& gradient = {});

    void drawLine(Point a,
                  Point b,
                  const Color& color,
                  float thickness = 1.f,
                  const GradientFill& gradient = {});

    void fillShadow(const ShadowShape& shadow,
                    const Color& color,
                    const GradientFill& gradient = {});

    void fillMask(const Rect& rect,
                  const Color& color,
                  const Rect& maskUV,
                  const GradientFill& gradient = {});

    // What an unmasked shape carries in its mask: a negative size no atlas rect
    // has, resolved to the opaque texel in the vertex stage.
    static Rect unmaskedUV();

    // How far past its box a shape's quad reaches, in points, so the coverage
    // ramp has somewhere to land. One point is enough at any scale the batch is
    // drawn at untransformed: the ramp itself is a device pixel wide, and a
    // point is never smaller than one. A transform that shrinks a shape is the
    // vertex stage's to make up for.
    static constexpr float antialiasMargin = 1.f;

private:
    // The core primitive every call above becomes: a parallelogram carrying a
    // rounded-box field of `halfSize`, grown by the antialiasing margin.
    void addShape(Point origin,
                  Point edgeX,
                  Point edgeY,
                  Point halfSize,
                  const Color& color,
                  const CornerRadii& radii,
                  const BorderWidths& borders,
                  const GradientFill& gradient);

    void addAxisAlignedShape(const Rect& rect,
                             const Color& color,
                             const CornerRadii& radii,
                             const BorderWidths& borders,
                             const GradientFill& gradient);

    void add(ShapeInstance& instance);

    static void setColor(ShapeInstance& instance, const Color& color);
    static void setMask(ShapeInstance& instance, const Rect& maskUV);
    static void setRadii(ShapeInstance& instance, const CornerRadii& radii);
    static void setGradient(ShapeInstance& instance, const GradientFill& gradient);

    Vector<ShapeInstance>& target;
    float transformSlot = 0.f;
    float minimumSize = 0.f;
};
} // namespace eacp::UI
