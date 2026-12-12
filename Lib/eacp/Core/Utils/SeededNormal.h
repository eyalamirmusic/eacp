#pragma once

#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

namespace eacp
{
// Standard normal values from splitmix64 through Box-Muller: the same sequence
// for a seed on every platform, where std::normal_distribution's output
// differs between standard libraries, and fast enough for millions of values.
class SeededNormal
{
public:
    explicit SeededNormal(unsigned seed)
        : state(seed)
    {
    }

    float next()
    {
        if (auto value = std::exchange(spare, std::nullopt))
            return *value;

        constexpr auto twoPi = 6.283185307179586;
        auto radius = std::sqrt(-2.0 * std::log(1.0 - nextUniform()));
        auto angle = twoPi * nextUniform();
        spare = (float) (radius * std::sin(angle));
        return (float) (radius * std::cos(angle));
    }

private:
    double nextUniform()
    {
        state += 0x9e3779b97f4a7c15ull;
        auto mixed = state;
        mixed = (mixed ^ (mixed >> 30)) * 0xbf58476d1ce4e5b9ull;
        mixed = (mixed ^ (mixed >> 27)) * 0x94d049bb133111ebull;
        mixed ^= mixed >> 31;
        return (double) (mixed >> 11) * 0x1.0p-53;
    }

    std::uint64_t state;
    std::optional<float> spare;
};

} // namespace eacp
