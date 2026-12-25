#pragma once

#include "AffineTransform.h"

namespace eacp::GPUWidgets
{
// A vector path stored as flattened polylines, for filling on the GPU. See the
// module README for usage.
class Path
{
public:
    // A fill treats every sub-path as closed.
    struct SubPath
    {
        Vector<Graphics::Point> points;
        bool closed = false;
    };

    Path() = default;

    void clear();
    bool isEmpty() const;

    // No point has a NaN or infinite coordinate.
    bool isFinite() const;

    // Maximum distance, in path units, between a curve and its polyline.
    // Affects curves added after the call.
    void setFlatness(float toleranceInPathUnits);
    constexpr float getFlatness() const { return flatness; }

    void moveTo(const Graphics::Point& target);
    void lineTo(const Graphics::Point& target);

    void quadTo(float controlX, float controlY, float endX, float endY);
    void cubicTo(float control1X,
                 float control1Y,
                 float control2X,
                 float control2Y,
                 float endX,
                 float endY);

    void close();

    // Each adds its own closed sub-path.
    void addRect(const Graphics::Rect& rect);
    void addRoundedRect(const Graphics::Rect& rect, float cornerRadius);
    void addEllipse(const Graphics::Rect& rect);

    // juce::Path semantics: radians clockwise from 12 o'clock, swept from
    // fromRadians towards toRadians.
    void addArc(const Graphics::Rect& ellipseBounds,
                float fromRadians,
                float toRadians,
                bool startAsNewSubPath = false);

    // rotationOfEllipse is in radians, clockwise.
    void addCentredArc(float centreX,
                       float centreY,
                       float radiusX,
                       float radiusY,
                       float rotationOfEllipse,
                       float fromRadians,
                       float toRadians,
                       bool startAsNewSubPath = false);

    // innerCircleProportionalSize 0 runs the wedge to the centre; up to 1 makes
    // it a ring segment.
    void addPieSegment(const Graphics::Rect& ellipseBounds,
                       float fromRadians,
                       float toRadians,
                       float innerCircleProportionalSize);

    void append(const Path& other);

    // Maps the flattened points, so scaling up also scales the flattening error.
    Path transformed(const AffineTransform& transform) const;

    void applyTransform(const AffineTransform& transform);
    Path scaled(float scaleX, float scaleY) const;

    Graphics::Rect getBounds() const;

    constexpr const Vector<SubPath>& getSubPaths() const { return subPaths; }

private:
    SubPath& currentSubPath();

    int segmentsForCurve(float secondDifference, int degree) const;
    int segmentsForArc(float radius, float sweep) const;

    Vector<SubPath> subPaths;
    Graphics::Point currentPoint;
    float flatness = 0.05f;
};
} // namespace eacp::GPUWidgets
