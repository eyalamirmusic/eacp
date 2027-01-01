#pragma once

#include <cstdint>
#include <span>
#include <string_view>

namespace eacp::Hashing
{
// 64-bit FNV-1a: stable across platforms, builds and runs. Not cryptographic.
std::uint64_t fnv1a64(std::string_view text);

// Standard XXH64, about ten times faster than fnv1a64 on large data. Not
// cryptographic.
std::uint64_t xxh64(std::span<const std::uint8_t> bytes, std::uint64_t seed = 0);
} // namespace eacp::Hashing
