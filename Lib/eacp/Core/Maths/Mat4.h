#pragma once

#include "../Utils/Containers.h"
#include "Quat.h"
#include "Vec.h"

#include <limits>

namespace eacp::Maths
{
// A transform as a glTF node or a Blender object holds one: scale, then rotate,
// then translate.
struct TRS
{
    Vec3 translation;
    Quat rotation;
    Vec3 scale {1.f, 1.f, 1.f};
};

// A 4x4 transform, stored column-major — values[column * 4 + row] — which is the
// layout Metal and HLSL both give a float4x4, so one of these uploads into a
// GPU::Uniform<Float4x4> byte for byte with nothing to transpose.
//
// The projections are right-handed with a [0, 1] depth range: the camera looks
// down -z, and the near plane maps to 0 rather than to -1. That is what Metal
// and D3D12 clip against, and what ShaderProgram's own perspective() builds, so
// a matrix assembled here and one assembled inside define() agree.
//
// A default-constructed Mat4 is the identity, not a block of zeros — the useful
// neutral value, and the one a transform left unset should behave as.
struct Mat4
{
    static Mat4 translation(const Vec3& offset);
    static Mat4 scale(const Vec3& factors);
    static Mat4 scale(float factor);

    static Mat4 rotationX(float radians);
    static Mat4 rotationY(float radians);
    static Mat4 rotationZ(float radians);

    // translation(offset) * rotation.toMat4() * scale(factors), assembled
    // directly.
    static Mat4
        fromTRS(const Vec3& offset, const Quat& rotation, const Vec3& factors);

    static Mat4 perspective(float aspect, float fovY, float nearZ, float farZ);

    // The same frustum with depth reversed: near lands on 1 and far on 0, for a
    // pass cleared to 0 and tested GreaterEqual. An infinite farZ is allowed,
    // the far plane then being at depth 0 in the limit.
    static Mat4
        perspectiveReversedZ(float aspect,
                             float fovY,
                             float nearZ,
                             float farZ = std::numeric_limits<float>::infinity());

    static Mat4 orthographic(
        float left, float right, float bottom, float top, float nearZ, float farZ);

    // The view matrix for a camera at eye looking at target. `up` only has to
    // point roughly upward; the part of it along the view direction is removed.
    static Mat4 lookAt(const Vec3& eye, const Vec3& target, const Vec3& up);

    constexpr float& at(int column, int row) { return values[column * 4 + row]; }

    constexpr const float& at(int column, int row) const
    {
        return values[column * 4 + row];
    }

    constexpr Vec4 column(int index) const
    {
        return {at(index, 0), at(index, 1), at(index, 2), at(index, 3)};
    }

    constexpr void setColumn(int index, const Vec4& value)
    {
        for (auto row = 0; row < 4; ++row)
            at(index, row) = value[row];
    }

    Mat4 transposed() const;

    // A singular matrix has no inverse, and the identity comes back for one, so
    // the result stays usable rather than turning into a block of NaNs.
    Mat4 inverted() const;

    // The determinant of the upper-left 3x3: how the transform scales volume,
    // translation and projection left out. Negative for a mirroring transform,
    // which is what flips a triangle's winding and so the face to cull.
    float linearDeterminant() const;

    // The inverse of fromTRS() for an affine matrix with no shear. The scales
    // come back positive except for a mirror (a negative linearDeterminant()),
    // whose flip is put on x alone, with the rotation that leaves; fromTRS()
    // of the result rebuilds the same matrix either way.
    TRS decompose() const;

    constexpr const float* data() const { return values.data(); }

    bool operator==(const Mat4&) const = default;

    // clang-format off
    Array<float, 16> values {1.f, 0.f, 0.f, 0.f,
                             0.f, 1.f, 0.f, 0.f,
                             0.f, 0.f, 1.f, 0.f,
                             0.f, 0.f, 0.f, 1.f};
    // clang-format on
};

Mat4 operator*(const Mat4& a, const Mat4& b);
Mat4& operator*=(Mat4& a, const Mat4& b);
Vec4 operator*(const Mat4& matrix, const Vec4& vector);

// A position: translated, and divided through by w so a projection matrix gives
// back the point it lands on rather than a homogeneous one.
Vec3 transformPoint(const Mat4& matrix, const Vec3& point);

// A direction: rotated and scaled, never translated. A normal wants the inverse
// transpose instead whenever the transform scales non-uniformly.
Vec3 transformDirection(const Mat4& matrix, const Vec3& direction);

// What to compare two matrices with: exact equality holds for one that was
// assembled rather than computed, and stops holding the moment a product or an
// inverse has rounded anything.
bool nearlyEqual(const Mat4& a, const Mat4& b, float allowed = tolerance);
} // namespace eacp::Maths
