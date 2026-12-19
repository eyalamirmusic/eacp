#pragma once

#include <cstdint>
#include <string_view>

namespace eacp::Hashing
{
// 64-bit FNV-1a: stable across platforms, builds and runs. Not cryptographic.
std::uint64_t fnv1a64(std::string_view text);
} // namespace eacp::Hashing
