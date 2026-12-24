#include "Path.h"

#include <cmath>

namespace eacp::Canvas
{
namespace
{
const auto ellipseKappa = 4.0 / 3.0 * (std::sqrt(2.0) - 1.0);
}

void Path::moveTo(Point point)
{
    elements.add({Verb::move, {point}});
    start = point;
    current = point;
    open = true;
}

void Path::ensureStarted()
{
    if (!open)
        moveTo(current);
}

void Path::lineTo(Point point)
{
    ensureStarted();
    elements.add({Verb::line, {point}});
    current = point;
}

void Path::quadTo(Point control, Point end)
{
    ensureStarted();
    elements.add({Verb::quad, {control, end}});
    current = end;
}

void Path::cubicTo(Point control1, Point control2, Point end)
{
    ensureStarted();
    elements.add({Verb::cubic, {control1, control2, end}});
    current = end;
}

void Path::close()
{
    if (!open)
        return;

    elements.add({Verb::close, {}});
    current = start;
    open = false;
}

void Path::addRect(const Rect& rect)
{
    auto right = rect.x + rect.width;
    auto top = rect.y + rect.height;
    moveTo({rect.x, rect.y});
    lineTo({right, rect.y});
    lineTo({right, top});
    lineTo({rect.x, top});
    close();
}

void Path::addEllipse(const Rect& bounds)
{
    auto rx = bounds.width / 2;
    auto ry = bounds.height / 2;
    auto cx = bounds.x + rx;
    auto cy = bounds.y + ry;
    auto kx = ellipseKappa * rx;
    auto ky = ellipseKappa * ry;

    moveTo({cx + rx, cy});
    cubicTo({cx + rx, cy + ky}, {cx + kx, cy + ry}, {cx, cy + ry});
    cubicTo({cx - kx, cy + ry}, {cx - rx, cy + ky}, {cx - rx, cy});
    cubicTo({cx - rx, cy - ky}, {cx - kx, cy - ry}, {cx, cy - ry});
    cubicTo({cx + kx, cy - ry}, {cx + rx, cy - ky}, {cx + rx, cy});
    close();
}

void Path::addRoundedRect(const Rect& rect, double cornerWidth, double cornerHeight)
{
    auto x = rect.x;
    auto y = rect.y;
    auto right = x + rect.width;
    auto top = y + rect.height;
    // A negative or NaN corner is none, as CGPathAddRoundedRect draws a
    // negative one.
    auto cw = cornerWidth > 0.0 ? cornerWidth : 0.0;
    auto ch = cornerHeight > 0.0 ? cornerHeight : 0.0;
    auto kw = ellipseKappa * cw;
    auto kh = ellipseKappa * ch;

    moveTo({right, y + rect.height / 2});
    lineTo({right, top - ch});
    cubicTo({right, top - ch + kh}, {right - cw + kw, top}, {right - cw, top});
    lineTo({x + cw, top});
    cubicTo({x + cw - kw, top}, {x, top - ch + kh}, {x, top - ch});
    lineTo({x, y + ch});
    cubicTo({x, y + ch - kh}, {x + cw - kw, y}, {x + cw, y});
    lineTo({right - cw, y});
    cubicTo({right - cw + kw, y}, {right, y + ch - kh}, {right, y + ch});
    close();
}

void Path::clear()
{
    elements.clear();
    start = {};
    current = {};
    open = false;
}

Point Transform::apply(Point point) const
{
    return {a * point.x + c * point.y + tx, b * point.x + d * point.y + ty};
}

Transform Transform::after(const Transform& first) const
{
    return {a * first.a + c * first.b,
            b * first.a + d * first.b,
            a * first.c + c * first.d,
            b * first.c + d * first.d,
            a * first.tx + c * first.ty + tx,
            b * first.tx + d * first.ty + ty};
}

bool Transform::isIdentity() const
{
    return a == 1.0 && b == 0.0 && c == 0.0 && d == 1.0 && tx == 0.0 && ty == 0.0;
}

double Transform::similarityScale() const
{
    auto rotates = a == d && b == -c;
    auto reflects = a == -d && b == c;

    if (!rotates && !reflects)
        return 0.0;

    return std::sqrt(a * a + b * b);
}

Path transformed(const Path& path, const Transform& transform)
{
    if (transform.isIdentity())
        return path;

    auto result = Path {};

    for (const auto& element: path.getElements())
    {
        const auto& p = element.points;
        auto map = [&](int i) { return transform.apply(p[i]); };

        switch (element.verb)
        {
            case Verb::move:
                result.moveTo(map(0));
                break;
            case Verb::line:
                result.lineTo(map(0));
                break;
            case Verb::quad:
                result.quadTo(map(0), map(1));
                break;
            case Verb::cubic:
                result.cubicTo(map(0), map(1), map(2));
                break;
            case Verb::close:
                result.close();
                break;
        }
    }

    return result;
}

bool isFinite(Point point)
{
    return std::isfinite(point.x) && std::isfinite(point.y);
}

bool isFinite(const Rect& rect)
{
    return std::isfinite(rect.x) && std::isfinite(rect.y)
           && std::isfinite(rect.width) && std::isfinite(rect.height);
}

bool isFinite(const Path& path)
{
    for (const auto& element: path.getElements())
        for (auto point: element.points)
            if (!isFinite(point))
                return false;

    return true;
}

bool isFinite(const Transform& transform)
{
    return isFinite(Point {transform.a, transform.b})
           && isFinite(Point {transform.c, transform.d})
           && isFinite(Point {transform.tx, transform.ty});
}
} // namespace eacp::Canvas
