#pragma once

#include <cstdint>

// The compute ray-query fallback's record layout: GPU/README.md, "The compute
// fallback".
namespace eacp::GPU::RayQueryFallback
{
inline constexpr std::uint32_t leafFlag = 0x80000000u;
inline constexpr std::uint32_t endLink = 0xffffffffu;
inline constexpr std::uint32_t opaqueFlag = 1u;

inline constexpr int recordWords = 4;
inline constexpr int headerRecords = 1;
inline constexpr int nodeRecords = 2;
inline constexpr int instanceRecords = 4;
inline constexpr int triangleRecords = 3;

constexpr int nodeCountFor(int leafCount)
{
    return leafCount > 0 ? 2 * leafCount - 1 : 0;
}
} // namespace eacp::GPU::RayQueryFallback
