#include "Mat4.h"

#include <cmath>
#include <utility>

namespace eacp::Maths
{
Mat4 Mat4::translation(const Vec3& offset)
{
    auto result = Mat4 {};
    result.setColumn(3, {offset.x, offset.y, offset.z, 1.f});

    return result;
}

Mat4 Mat4::scale(const Vec3& factors)
{
    auto result = Mat4 {};

    for (auto axis = 0; axis < 3; ++axis)
        result.at(axis, axis) = factors[axis];

    return result;
}

Mat4 Mat4::scale(float factor)
{
    return scale(Vec3 {factor, factor, factor});
}

Mat4 Mat4::orthographic(
    float left, float right, float bottom, float top, float nearZ, float farZ)
{
    auto width = right - left;
    auto height = top - bottom;
    auto depth = nearZ - farZ;

    auto result = Mat4 {};
    result.setColumn(0, {2.f / width, 0.f, 0.f, 0.f});
    result.setColumn(1, {0.f, 2.f / height, 0.f, 0.f});
    result.setColumn(2, {0.f, 0.f, 1.f / depth, 0.f});
    result.setColumn(
        3, {-(right + left) / width, -(top + bottom) / height, nearZ / depth, 1.f});

    return result;
}

Mat4 Mat4::transposed() const
{
    auto result = Mat4 {};

    for (auto column = 0; column < 4; ++column)
        for (auto row = 0; row < 4; ++row)
            result.at(row, column) = at(column, row);

    return result;
}

static void swapMat4Rows(Mat4& matrix, int a, int b)
{
    for (auto column = 0; column < 4; ++column)
        std::swap(matrix.at(column, a), matrix.at(column, b));
}

// Gauss-Jordan with partial pivoting: `working` is driven to the identity and
// the same operations, applied to a matrix that starts as the identity, leave
// the inverse behind.
Mat4 Mat4::inverted() const
{
    auto working = *this;
    auto result = Mat4 {};

    for (auto pivot = 0; pivot < 4; ++pivot)
    {
        auto best = pivot;

        for (auto row = pivot + 1; row < 4; ++row)
            if (magnitude(working.at(pivot, row))
                > magnitude(working.at(pivot, best)))
                best = row;

        if (magnitude(working.at(pivot, best)) < epsilon)
            return {};

        swapMat4Rows(working, pivot, best);
        swapMat4Rows(result, pivot, best);

        auto inversePivot = 1.f / working.at(pivot, pivot);

        for (auto column = 0; column < 4; ++column)
        {
            working.at(column, pivot) *= inversePivot;
            result.at(column, pivot) *= inversePivot;
        }

        for (auto row = 0; row < 4; ++row)
        {
            if (row == pivot)
                continue;

            auto factor = working.at(pivot, row);

            for (auto column = 0; column < 4; ++column)
            {
                working.at(column, row) -= factor * working.at(column, pivot);
                result.at(column, row) -= factor * result.at(column, pivot);
            }
        }
    }

    return result;
}

float Mat4::linearDeterminant() const
{
    return dot(column(0).xyz(), cross(column(1).xyz(), column(2).xyz()));
}

Mat4 operator*(const Mat4& a, const Mat4& b)
{
    auto result = Mat4 {};

    for (auto column = 0; column < 4; ++column)
        for (auto row = 0; row < 4; ++row)
        {
            auto sum = 0.f;

            for (auto k = 0; k < 4; ++k)
                sum += a.at(k, row) * b.at(column, k);

            result.at(column, row) = sum;
        }

    return result;
}

Mat4& operator*=(Mat4& a, const Mat4& b)
{
    return a = a * b;
}

Vec4 operator*(const Mat4& matrix, const Vec4& vector)
{
    auto result = Vec4 {};

    for (auto row = 0; row < 4; ++row)
    {
        auto sum = 0.f;

        for (auto column = 0; column < 4; ++column)
            sum += matrix.at(column, row) * vector[column];

        result[row] = sum;
    }

    return result;
}

Vec3 transformPoint(const Mat4& matrix, const Vec3& point)
{
    auto transformed = matrix * Vec4 {point.x, point.y, point.z, 1.f};

    if (transformed.w == 0.f)
        return transformed.xyz();

    return transformed.xyz() / transformed.w;
}

Vec3 transformDirection(const Mat4& matrix, const Vec3& direction)
{
    auto transformed = matrix * Vec4 {direction.x, direction.y, direction.z, 0.f};
    return transformed.xyz();
}

bool nearlyEqual(const Mat4& a, const Mat4& b, float allowed)
{
    for (auto column = 0; column < 4; ++column)
        for (auto row = 0; row < 4; ++row)
            if (!nearlyEqual(a.at(column, row), b.at(column, row), allowed))
                return false;

    return true;
}

Mat4 Mat4::rotationX(float radians)
{
    auto c = std::cos(radians);
    auto s = std::sin(radians);

    auto result = Mat4 {};
    result.setColumn(1, {0.f, c, s, 0.f});
    result.setColumn(2, {0.f, -s, c, 0.f});

    return result;
}

Mat4 Mat4::rotationY(float radians)
{
    auto c = std::cos(radians);
    auto s = std::sin(radians);

    auto result = Mat4 {};
    result.setColumn(0, {c, 0.f, -s, 0.f});
    result.setColumn(2, {s, 0.f, c, 0.f});

    return result;
}

Mat4 Mat4::rotationZ(float radians)
{
    auto c = std::cos(radians);
    auto s = std::sin(radians);

    auto result = Mat4 {};
    result.setColumn(0, {c, s, 0.f, 0.f});
    result.setColumn(1, {-s, c, 0.f, 0.f});

    return result;
}

Mat4 Mat4::fromTRS(const Vec3& offset, const Quat& rotation, const Vec3& factors)
{
    auto result = rotation.toMat4();

    for (auto axis = 0; axis < 3; ++axis)
        result.setColumn(axis, result.column(axis) * factors[axis]);

    result.setColumn(3, {offset.x, offset.y, offset.z, 1.f});

    return result;
}

TRS Mat4::decompose() const
{
    auto factors = Vec3 {
        length(column(0).xyz()), length(column(1).xyz()), length(column(2).xyz())};

    if (linearDeterminant() < 0.f)
        factors.x = -factors.x;

    return {column(3).xyz(), Quat::fromMat4(*this), factors};
}

Mat4 Mat4::perspective(float aspect, float fovY, float nearZ, float farZ)
{
    auto focal = 1.f / std::tan(fovY * 0.5f);

    auto result = Mat4 {};
    result.setColumn(0, {focal / aspect, 0.f, 0.f, 0.f});
    result.setColumn(1, {0.f, focal, 0.f, 0.f});
    result.setColumn(2, {0.f, 0.f, farZ / (nearZ - farZ), -1.f});
    result.setColumn(3, {0.f, 0.f, (farZ * nearZ) / (nearZ - farZ), 0.f});

    return result;
}

Mat4 Mat4::perspectiveReversedZ(float aspect, float fovY, float nearZ, float farZ)
{
    auto result = perspective(aspect, fovY, nearZ, farZ);

    // The finite form's limit as farZ grows, since inf / inf would be a NaN.
    const auto infinite = std::isinf(farZ);
    const auto zScale = infinite ? 0.f : nearZ / (farZ - nearZ);
    const auto zOffset = infinite ? nearZ : (farZ * nearZ) / (farZ - nearZ);

    result.setColumn(2, {0.f, 0.f, zScale, -1.f});
    result.setColumn(3, {0.f, 0.f, zOffset, 0.f});

    return result;
}

Mat4 Mat4::lookAt(const Vec3& eye, const Vec3& target, const Vec3& up)
{
    // Backward rather than forward: the camera looks down -z, so the third
    // basis vector of a right-handed frame points behind it.
    auto back = normalize(eye - target);
    auto right = normalize(cross(up, back));
    auto trueUp = cross(back, right);

    auto result = Mat4 {};
    result.setColumn(0, {right.x, trueUp.x, back.x, 0.f});
    result.setColumn(1, {right.y, trueUp.y, back.y, 0.f});
    result.setColumn(2, {right.z, trueUp.z, back.z, 0.f});
    result.setColumn(3, {-dot(right, eye), -dot(trueUp, eye), -dot(back, eye), 1.f});

    return result;
}
} // namespace eacp::Maths
