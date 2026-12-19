#pragma once

#include "../Primitives/Primitives.h"

#include <functional>

namespace eacp::Graphics
{

// The side the user is dragging. Both is a corner or a resize with no edge; a
// constraint treats it as Width.
enum class ResizeAxis
{
    Width,
    Height,
    Both
};

// Content points, not the outer frame.
struct ResizeRequest
{
    Point size;
    ResizeAxis axis = ResizeAxis::Both;
};

// Maps a proposed content size to the one the window may take, before it is
// applied. Return request.size to accept it.
using SizeConstraint = std::function<Point(const ResizeRequest&)>;

// `dragStart` is the size when the drag began, not the current size.
ResizeAxis resizeAxisBetween(Point dragStart, Point proposed);

// The largest constrained size no bigger than `available` on either side.
Point fitWithin(const SizeConstraint& constraint, Point available);

// Keeps the content less `fixed` at `ratio`, and `fixed` at its thickness.
// Only the ratio's proportion is read; a non-positive side locks nothing.
struct AspectRatioLock
{
    AspectRatioLock(Point ratioToUse, Insets fixedToUse = {});

    Point operator()(const ResizeRequest& request) const;

    // Where the locked content goes within `bounds`, in whole points, centred
    // when `bounds` is not a size the lock allows.
    Rect lockedArea(const Rect& bounds) const;

    // Whether the lock hands `size` back unchanged from either axis.
    bool allows(Point size) const;

    bool isLocking() const;

    Point ratio;
    Insets fixed;
};

} // namespace eacp::Graphics
