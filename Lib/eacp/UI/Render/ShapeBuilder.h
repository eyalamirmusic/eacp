#pragma once

#include "../Common.h"
#include "Gradient.h"

namespace eacp::UI
{
struct ShadowShape;

// Eleven float4s, read by the retained shader with read4: the layout is a
// contract with ShapeBatch's shaders. Lengths are in points.
struct ShapeInstance
{
    float origin[2];
    float edgeX[2];
    float edgeY[2];

    float halfSize[2];
    float halfExtent[2];

    // Transform slot (0 is the identity), then minimum size in view points.
    float space[2];

    float color[4];

    // In CornerRadii order, fitted to the box.
    float radii[4];

    // In BorderWidths order.
    float borders[4];

    float gradient[4];

    // Gradient translation x and y, ramp row, spread mode.
    float gradientRamp[4];

    // Atlas rect u, v, width, height, or ShapeBuilder::unmaskedUV().
    float mask[4];

    // Edge ramp scale, has blur, is border, gradient kind (0 for none).
    float flags[4];

    // Caster centre offset x and y, caster outset, is inset.
    float caster[4];
};

static_assert(sizeof(ShapeInstance) == 11 * 4 * sizeof(float));

// Appends ShapeInstances to the list it was given.
class ShapeBuilder
{
public:
    explicit ShapeBuilder(Vector<ShapeInstance>& targetToUse,
                          int transformSlotToUse = 0,
                          float minimumSizeToUse = 0.f);

    // In view points per axis; 0 draws true size. Shadows and masks ignore it.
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

    static Rect unmaskedUV();

    // In points.
    static constexpr float antialiasMargin = 1.f;

private:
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
