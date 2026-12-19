#pragma once

namespace eacp::Geometry
{
template <typename T>
struct Point
{
    Point() = default;

    Point(T xToUse, T yToUse);

    // For int, the length and the unit vector are rounded.
    T length() const;
    T distanceTo(const Point& other) const;
    Point normalized() const;

    template <typename U>
    Point<U> to() const;

    Point operator+(const Point& other) const;
    Point operator-(const Point& other) const;

    bool operator==(const Point&) const = default;

    T x = T {};
    T y = T {};
};

// In points.
template <typename T>
struct Insets
{
    Point<T> size() const;

    bool operator==(const Insets&) const = default;

    T top = T {};
    T left = T {};
    T bottom = T {};
    T right = T {};
};

// y grows downward: y = 0 is the top edge.
template <typename T>
struct Rectangle
{
    Rectangle() = default;

    Rectangle(T xToUse, T yToUse, T wToUse, T hToUse);

    Rectangle getRelative(const Rectangle& ratio) const;

    // For int, an axis with no extent maps every point to 0.
    Point<T> getRelativePoint(const Point<T>& point) const;

    bool contains(const Point<T>& point) const;
    bool contains(const Rectangle& other) const;

    // True for a negative width or height too.
    bool isEmpty() const;

    bool intersects(const Rectangle& other) const;

    // Empty when there is no overlap.
    Rectangle intersection(const Rectangle& other) const;

    Rectangle inset(T amount) const;
    Rectangle inset(T horizontal, T vertical) const;
    Rectangle inset(const Insets<T>& insets) const;

    Rectangle withX(T newX) const;
    Rectangle withY(T newY) const;
    Rectangle withWidth(T newW) const;
    Rectangle withHeight(T newH) const;
    Rectangle withPosition(T newX, T newY) const;
    Rectangle withSize(T newW, T newH) const;

    Rectangle fromLeft(T width, T margin = T {}) const;
    Rectangle fromRight(T width, T margin = T {}) const;
    Rectangle fromTop(T height, T margin = T {}) const;
    Rectangle fromBottom(T height, T margin = T {}) const;

    Rectangle removeFromLeft(T amount);
    Rectangle removeFromRight(T amount);
    Rectangle removeFromTop(T amount);
    Rectangle removeFromBottom(T amount);

    // For int, the half extents are truncated toward zero.
    Point<T> center() const;

    T left() const;
    T right() const;
    T top() const;
    T bottom() const;

    template <typename U>
    Rectangle<U> to() const;

    // The smallest rectangle of whole U units covering this one.
    template <typename U>
    Rectangle<U> roundedOutwardTo() const;

    bool operator==(const Rectangle&) const = default;

    T x = T {};
    T y = T {};
    T w = T {};
    T h = T {};
};

extern template struct Point<float>;
extern template struct Point<double>;
extern template struct Point<int>;

extern template struct Insets<float>;
extern template struct Insets<double>;
extern template struct Insets<int>;

extern template struct Rectangle<float>;
extern template struct Rectangle<double>;
extern template struct Rectangle<int>;
} // namespace eacp::Geometry
