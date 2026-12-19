#pragma once

#include "../Utils/Containers.h"
#include "Quat.h"
#include "Vec.h"

#include <limits>

namespace eacp::Maths
{
// Applied as scale, then rotate, then translate.
struct TRS
{
    Vec3 translation;
    Quat rotation;
    Vec3 scale {1.f, 1.f, 1.f};
};

// Column-major (values[column * 4 + row]); projections are right-handed with a
// [0, 1] depth range. Defaults to the identity.
struct Mat4
{
    static Mat4 translation(const Vec3& offset);
    static Mat4 scale(const Vec3& factors);
    static Mat4 scale(float factor);

    static Mat4 rotationX(float radians);
    static Mat4 rotationY(float radians);
    static Mat4 rotationZ(float radians);

    // translation(offset) * rotation.toMat4() * scale(factors).
    static Mat4
        fromTRS(const Vec3& offset, const Quat& rotation, const Vec3& factors);

    static Mat4 perspective(float aspect, float fovY, float nearZ, float farZ);

    // Near maps to 1 and far to 0; farZ may be infinite.
    static Mat4
        perspectiveReversedZ(float aspect,
                             float fovY,
                             float nearZ,
                             float farZ = std::numeric_limits<float>::infinity());

    static Mat4 orthographic(
        float left, float right, float bottom, float top, float nearZ, float farZ);

    // `up` only has to point roughly upward.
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

    // The identity for a singular matrix.
    Mat4 inverted() const;

    // Of the upper-left 3x3; negative for a mirroring transform.
    float linearDeterminant() const;

    // The inverse of fromTRS() for an affine matrix with no shear; a mirror's
    // flip goes on the x scale.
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

// Divides through by w.
Vec3 transformPoint(const Mat4& matrix, const Vec3& point);

// Never translated; not for normals under non-uniform scale.
Vec3 transformDirection(const Mat4& matrix, const Vec3& direction);

bool nearlyEqual(const Mat4& a, const Mat4& b, float allowed = tolerance);
} // namespace eacp::Maths
