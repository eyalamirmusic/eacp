#include "Quat.h"
#include "Mat4.h"

#include <cmath>

namespace eacp::Maths
{
static Quat scaledQuat(const Quat& q, float factor)
{
    return {q.x * factor, q.y * factor, q.z * factor, q.w * factor};
}

static Quat addedQuats(const Quat& a, const Quat& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Quat Quat::fromAxisAngle(const Vec3& axis, float radians)
{
    auto direction = normalize(axis);

    if (direction == Vec3 {})
        return {};

    auto half = radians * 0.5f;
    auto v = direction * std::sin(half);

    return {v.x, v.y, v.z, std::cos(half)};
}

Quat Quat::fromEuler(const Vec3& radians)
{
    return fromAxisAngle({0.f, 0.f, 1.f}, radians.z)
           * fromAxisAngle({0.f, 1.f, 0.f}, radians.y)
           * fromAxisAngle({1.f, 0.f, 0.f}, radians.x);
}

// Shepperd's method: the square root is taken of whichever of w, x, y or z is
// largest, so the division that recovers the other three never nears zero.
static Quat quatFromRotationColumns(const Vec3& c0, const Vec3& c1, const Vec3& c2)
{
    auto trace = c0.x + c1.y + c2.z;

    if (trace > 0.f)
    {
        auto s = std::sqrt(trace + 1.f) * 2.f;
        return {(c1.z - c2.y) / s, (c2.x - c0.z) / s, (c0.y - c1.x) / s, 0.25f * s};
    }

    if (c0.x > c1.y && c0.x > c2.z)
    {
        auto s = std::sqrt(1.f + c0.x - c1.y - c2.z) * 2.f;
        return {0.25f * s, (c1.x + c0.y) / s, (c2.x + c0.z) / s, (c1.z - c2.y) / s};
    }

    if (c1.y > c2.z)
    {
        auto s = std::sqrt(1.f + c1.y - c0.x - c2.z) * 2.f;
        return {(c1.x + c0.y) / s, 0.25f * s, (c2.y + c1.z) / s, (c2.x - c0.z) / s};
    }

    auto s = std::sqrt(1.f + c2.z - c0.x - c1.y) * 2.f;
    return {(c2.x + c0.z) / s, (c2.y + c1.z) / s, 0.25f * s, (c0.y - c1.x) / s};
}

Quat Quat::fromMat4(const Mat4& matrix)
{
    auto c0 = normalize(matrix.column(0).xyz());
    auto c1 = normalize(matrix.column(1).xyz());
    auto c2 = normalize(matrix.column(2).xyz());

    if (matrix.linearDeterminant() < 0.f)
        c0 = -c0;

    return normalize(quatFromRotationColumns(c0, c1, c2));
}

Mat4 Quat::toMat4() const
{
    auto xx = x * x;
    auto yy = y * y;
    auto zz = z * z;
    auto xy = x * y;
    auto xz = x * z;
    auto yz = y * z;
    auto wx = w * x;
    auto wy = w * y;
    auto wz = w * z;

    auto result = Mat4 {};
    result.setColumn(0,
                     {1.f - 2.f * (yy + zz), 2.f * (xy + wz), 2.f * (xz - wy), 0.f});
    result.setColumn(1,
                     {2.f * (xy - wz), 1.f - 2.f * (xx + zz), 2.f * (yz + wx), 0.f});
    result.setColumn(2,
                     {2.f * (xz + wy), 2.f * (yz - wx), 1.f - 2.f * (xx + yy), 0.f});

    return result;
}

Quat Quat::inverse() const
{
    auto squaredLength = dot(*this, *this);

    if (squaredLength < epsilon * epsilon)
        return {};

    return scaledQuat(conjugate(), 1.f / squaredLength);
}

Quat normalize(const Quat& q)
{
    auto size = std::sqrt(dot(q, q));
    return size > epsilon ? scaledQuat(q, 1.f / size) : Quat {};
}

Quat slerp(const Quat& from, const Quat& to, float amount)
{
    auto cosine = dot(from, to);
    auto target = to;

    if (cosine < 0.f)
    {
        cosine = -cosine;
        target = scaledQuat(to, -1.f);
    }

    constexpr auto nearlyParallel = 0.9995f;

    if (cosine > nearlyParallel)
    {
        auto offset = addedQuats(target, scaledQuat(from, -1.f));
        return normalize(addedQuats(from, scaledQuat(offset, amount)));
    }

    auto angle = std::acos(cosine);
    auto sine = std::sin(angle);
    auto fromWeight = std::sin((1.f - amount) * angle) / sine;
    auto toWeight = std::sin(amount * angle) / sine;

    return addedQuats(scaledQuat(from, fromWeight), scaledQuat(target, toWeight));
}
} // namespace eacp::Maths
