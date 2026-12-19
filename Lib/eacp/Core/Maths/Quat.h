#pragma once

#include "Vec.h"

namespace eacp::Maths
{
struct Mat4;

// glTF order, w the scalar part. The rotating functions assume a unit
// quaternion. q * p is the rotation p followed by q.
struct Quat
{
    static constexpr Quat identity() { return {}; }

    // The identity for a zero-length axis.
    static Quat fromAxisAngle(const Vec3& axis, float radians);

    // Radians about fixed x, then y, then z (Blender's XYZ Euler).
    static Quat fromEuler(const Vec3& radians);

    // Scale is divided out; a mirror is undone on x, as Mat4::decompose() does.
    // Needs a non-zero scale on every axis.
    static Quat fromMat4(const Mat4& matrix);

    Mat4 toMat4() const;

    constexpr Vec3 xyz() const { return {x, y, z}; }

    constexpr Quat conjugate() const { return {-x, -y, -z, w}; }

    // The identity for a zero quaternion.
    Quat inverse() const;

    bool operator==(const Quat&) const = default;

    float x = 0.f;
    float y = 0.f;
    float z = 0.f;
    float w = 1.f;
};

constexpr Quat operator*(const Quat& a, const Quat& b)
{
    auto av = a.xyz();
    auto bv = b.xyz();
    auto v = bv * a.w + av * b.w + cross(av, bv);

    return {v.x, v.y, v.z, a.w * b.w - dot(av, bv)};
}

constexpr Quat& operator*=(Quat& a, const Quat& b)
{
    return a = a * b;
}

constexpr Vec3 operator*(const Quat& rotation, const Vec3& vector)
{
    auto axis = rotation.xyz();
    auto turned = cross(axis, vector) * 2.f;

    return vector + turned * rotation.w + cross(axis, turned);
}

constexpr float dot(const Quat& a, const Quat& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

// The identity below epsilon length.
Quat normalize(const Quat& q);

// Takes the shorter arc.
Quat slerp(const Quat& from, const Quat& to, float amount);

// Component-wise: q and -q are not nearly equal.
constexpr bool nearlyEqual(const Quat& a, const Quat& b, float allowed = tolerance)
{
    return nearlyEqual(a.x, b.x, allowed) && nearlyEqual(a.y, b.y, allowed)
           && nearlyEqual(a.z, b.z, allowed) && nearlyEqual(a.w, b.w, allowed);
}
} // namespace eacp::Maths
