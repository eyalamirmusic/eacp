#pragma once

#include "Pimpl.h"

#include <cstdint>
#include <type_traits>

namespace eacp
{
class Random
{
public:
    Random();
    Random(unsigned int seed);

    double getNext(double min, double max);
    std::int64_t getNextInteger(std::int64_t min, std::int64_t max);

    // Integral types draw from [min, max]; floating types from [min, max).
    template <typename T>
    T get(T min, T max)
    {
        if constexpr (std::is_integral_v<T>)
            return static_cast<T>(getNextInteger(static_cast<std::int64_t>(min),
                                                 static_cast<std::int64_t>(max)));
        else
            return static_cast<T>(
                getNext(static_cast<double>(min), static_cast<double>(max)));
    }

private:
    struct Impl;
    Pimpl<Impl> impl;
};

} // namespace eacp
