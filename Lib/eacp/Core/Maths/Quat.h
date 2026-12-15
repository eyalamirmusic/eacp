#pragma once

#include "Vec.h"

namespace eacp::Maths
{
struct Mat4;

// A rotation as a unit quaternion, components in glTF's order (x, y, z, w) with
// w the scalar part, so a glTF node's `rotation` array reads straight into one
// and one uploads as the Float4 a shader reads (GPU/Codegen/MathValues.h).
//
// A default-constructed Quat is the identity. The rotating functions assume a
// unit quaternion; normalize() makes one out of anything but zero.
//
// q * p is the rotation p followed by q, the same order as the matrices':
// (q * p).toMat4() == q.toMat4() * p.toMat4().
struct Quat
{
    static constexpr Quat identity() { return {}; }

    // A zero-length axis has no direction to turn about, and gives the identity.
    static Quat fromAxisAngle(const Vec3& axis, float radians);

    // Radians about x, then y, then z, each about the fixed world axes: Blender's
    // default XYZ Euler mode, and the same rotation as
    // Mat4::rotationZ(z) * Mat4::rotationY(y) * Mat4::rotationX(x).
    static Quat fromEuler(const Vec3& radians);

    // The rotation part of a transform: translation is ignored and each basis
    // column's length (its scale) divided out. A mirroring matrix has no
    // rotation that matches it, so its x column is negated first, the same
    // choice Mat4::decompose() makes. A zero scale on any axis leaves nothing
    // to recover the rotation from.
    static Quat fromMat4(const Mat4& matrix);

    Mat4 toMat4() const;

    constexpr Vec3 xyz() const { return {x, y, z}; }

    constexpr Quat conjugate() const { return {-x, -y, -z, w}; }

    // The conjugate for a unit quaternion. A zero one has no inverse, and the
    // identity comes back for it, as Mat4::inverted() does for a singular one.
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

// A quaternion shorter than epsilon has no rotation worth keeping, so it comes
// back as the identity rather than as NaNs.
Quat normalize(const Quat& q);

// Spherical interpolation at constant angular speed. q and -q are the same
// rotation, so the shorter of the two arcs is taken; quaternions too close to
// divide by the arc's sine are blended linearly and normalized instead.
Quat slerp(const Quat& from, const Quat& to, float amount);

// Component-wise, so q and -q, the same rotation, are not nearly equal.
constexpr bool nearlyEqual(const Quat& a, const Quat& b, float allowed = tolerance)
{
    return nearlyEqual(a.x, b.x, allowed) && nearlyEqual(a.y, b.y, allowed)
           && nearlyEqual(a.z, b.z, allowed) && nearlyEqual(a.w, b.w, allowed);
}
} // namespace eacp::Maths
