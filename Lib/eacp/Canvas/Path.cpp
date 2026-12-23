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
    auto cw = cornerWidth;
    auto ch = cornerHeight;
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
} // namespace eacp::Canvas
