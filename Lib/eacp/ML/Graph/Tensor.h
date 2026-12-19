#pragma once

#include "../Common.h"

#include <initializer_list>
#include <string>

namespace eacp::ML
{
enum class DType
{
    float16,
    float32,
    int32
};

std::string toString(DType type);

// Outermost first. reshape infers its one `unknown` dimension.
struct Shape
{
    static constexpr int unknown = -1;

    Shape() = default;
    Shape(std::initializer_list<int> dimsToUse);
    explicit Shape(const Vector<int>& dimsToUse);

    int rank() const;
    int operator[](int axis) const;

    bool isFixed() const;
    std::int64_t count() const;

    bool operator==(const Shape& other) const;
    bool operator!=(const Shape& other) const;

    std::string toString() const;

    Vector<int> dims;
};

// Meaningful only in the Graph that made it.
struct Tensor
{
    constexpr bool isValid() const { return id >= 0; }

    bool operator==(const Tensor& other) const = default;

    int id = -1;
};
} // namespace eacp::ML
