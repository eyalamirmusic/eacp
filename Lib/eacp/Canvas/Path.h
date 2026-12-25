#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <array>

namespace eacp::Canvas
{
struct Point
{
    double x = 0.0;
    double y = 0.0;
};

struct Rect
{
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
};

enum class FillRule
{
    nonZero,
    evenOdd
};

enum class Verb
{
    move,
    line,
    quad,
    cubic,
    close
};

// Points in pixels, y up from the bitmap's bottom edge. A quad's control point
// is points[0] and its end points[1]; a cubic's end is points[2].
struct PathElement
{
    Verb verb = Verb::move;
    std::array<Point, 3> points {};
};

class Path
{
public:
    void moveTo(Point point);
    void lineTo(Point point);
    void quadTo(Point control, Point end);
    void cubicTo(Point control1, Point control2, Point end);
    void close();

    void addRect(const Rect& rect);
    void addEllipse(const Rect& bounds);
    void addRoundedRect(const Rect& rect, double cornerWidth, double cornerHeight);

    void clear();
    bool isEmpty() const { return elements.empty(); }
    const Vector<PathElement>& getElements() const { return elements; }

private:
    void ensureStarted();

    Vector<PathElement> elements;
    Point start;
    Point current;
    bool open = false;
};

// An affine map as CGAffineTransform: x' = a x + c y + tx, y' = b x + d y + ty.
struct Transform
{
    double a = 1.0;
    double b = 0.0;
    double c = 0.0;
    double d = 1.0;
    double tx = 0.0;
    double ty = 0.0;

    Point apply(Point point) const;

    // This transform applied after `first`.
    Transform after(const Transform& first) const;

    bool isIdentity() const;

    // The scale of a rotation, reflection and uniform scale, or 0 for any
    // other map.
    double similarityScale() const;
};

Path transformed(const Path& path, const Transform& transform);

// Whether every coordinate is a finite number: a path, point, rect or
// transform with a NaN or an infinity draws nothing (README, Bad input).
bool isFinite(Point point);
bool isFinite(const Rect& rect);
bool isFinite(const Path& path);
bool isFinite(const Transform& transform);
} // namespace eacp::Canvas
