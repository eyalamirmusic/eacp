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
} // namespace eacp::Canvas
