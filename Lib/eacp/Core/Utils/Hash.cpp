#include "Hash.h"

#include <bit>
#include <cstddef>
#include <cstring>

namespace eacp::Hashing
{
namespace
{
constexpr auto xxhPrime1 = std::uint64_t {0x9e3779b185ebca87ull};
constexpr auto xxhPrime2 = std::uint64_t {0xc2b2ae3d27d4eb4full};
constexpr auto xxhPrime3 = std::uint64_t {0x165667b19e3779f9ull};
constexpr auto xxhPrime4 = std::uint64_t {0x85ebca77c2b2ae63ull};
constexpr auto xxhPrime5 = std::uint64_t {0x27d4eb2f165667c5ull};

template <typename Word>
std::uint64_t littleEndianAt(const std::uint8_t* bytes)
{
    static_assert(std::endian::native == std::endian::little);

    auto word = Word {};
    std::memcpy(&word, bytes, sizeof(word));
    return word;
}

std::uint64_t xxhRound(std::uint64_t lane, std::uint64_t word)
{
    return std::rotl(lane + word * xxhPrime2, 31) * xxhPrime1;
}

std::uint64_t xxhMergeLane(std::uint64_t hash, std::uint64_t lane)
{
    return (hash ^ xxhRound(0, lane)) * xxhPrime1 + xxhPrime4;
}
} // namespace

std::uint64_t fnv1a64(std::string_view text)
{
    constexpr auto offsetBasis = std::uint64_t {14695981039346656037ull};
    constexpr auto prime = std::uint64_t {1099511628211ull};

    auto hash = offsetBasis;

    for (auto c: text)
    {
        hash ^= static_cast<std::uint8_t>(c);
        hash *= prime;
    }

    return hash;
}

std::uint64_t xxh64(std::span<const std::uint8_t> bytes, std::uint64_t seed)
{
    constexpr auto stripeSize = std::size_t {32};

    const auto* at = bytes.data();
    auto left = bytes.size();
    auto hash = seed + xxhPrime5;

    if (left >= stripeSize)
    {
        auto lane1 = seed + xxhPrime1 + xxhPrime2;
        auto lane2 = seed + xxhPrime2;
        auto lane3 = seed;
        auto lane4 = seed - xxhPrime1;

        for (; left >= stripeSize; at += stripeSize, left -= stripeSize)
        {
            lane1 = xxhRound(lane1, littleEndianAt<std::uint64_t>(at));
            lane2 = xxhRound(lane2, littleEndianAt<std::uint64_t>(at + 8));
            lane3 = xxhRound(lane3, littleEndianAt<std::uint64_t>(at + 16));
            lane4 = xxhRound(lane4, littleEndianAt<std::uint64_t>(at + 24));
        }

        hash = std::rotl(lane1, 1) + std::rotl(lane2, 7) + std::rotl(lane3, 12)
               + std::rotl(lane4, 18);

        for (auto lane: {lane1, lane2, lane3, lane4})
            hash = xxhMergeLane(hash, lane);
    }

    hash += bytes.size();

    for (; left >= 8; at += 8, left -= 8)
    {
        hash ^= xxhRound(0, littleEndianAt<std::uint64_t>(at));
        hash = std::rotl(hash, 27) * xxhPrime1 + xxhPrime4;
    }

    if (left >= 4)
    {
        hash ^= littleEndianAt<std::uint32_t>(at) * xxhPrime1;
        hash = std::rotl(hash, 23) * xxhPrime2 + xxhPrime3;
        at += 4;
        left -= 4;
    }

    for (; left > 0; ++at, --left)
    {
        hash ^= *at * xxhPrime5;
        hash = std::rotl(hash, 11) * xxhPrime1;
    }

    hash = (hash ^ (hash >> 33)) * xxhPrime2;
    hash = (hash ^ (hash >> 29)) * xxhPrime3;
    return hash ^ (hash >> 32);
}

} // namespace eacp::Hashing
