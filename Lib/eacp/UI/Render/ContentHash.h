#pragma once

#include <bit>
#include <cstdint>

namespace eacp::UI
{
// FNV-1a; floats by bit pattern, with -0 folded into 0. Compare the content on
// a match too: keys collide.
class ContentHash
{
public:
    constexpr void mix(std::uint32_t bits)
    {
        for (auto byte = 0; byte < 4; ++byte)
        {
            hash ^= (bits >> (byte * 8)) & 0xffu;
            hash *= prime;
        }
    }

    constexpr void mix(float value)
    {
        if (value == 0.f)
            value = 0.f;

        mix(std::bit_cast<std::uint32_t>(value));
    }

    constexpr void mix(bool value) { mix((std::uint32_t) value); }
    constexpr void mix(int value) { mix((std::uint32_t) value); }

    constexpr std::uint64_t get() const { return hash; }

private:
    static constexpr std::uint64_t prime = 1099511628211ull;

    std::uint64_t hash = 14695981039346656037ull;
};
} // namespace eacp::UI
