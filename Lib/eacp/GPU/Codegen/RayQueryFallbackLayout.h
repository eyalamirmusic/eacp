#pragma once

#include <cstdint>

// The records eacp's compute ray-query fallback traces: what a
// TopLevelAccelerationStructure built without hardware ray tracing holds in
// its one storage buffer, and what a shader whose ray queries were lowered
// (ShaderGraph::withRayQueriesLowered) reads from the slot its
// Uniform<AccelerationStructure> took. Every record is four 32-bit words,
// read as a UInt4; a float is stored as its bits.
//
//  - record 0, the header: (instance count, first top-level node record,
//    first instance record, last record). A walk reads no record past the
//    last, whatever index it computes: a compiler may load both sides of a
//    branch (FXC flattens them), and D3D12 binds the buffer as a root
//    descriptor, which checks no bounds.
//  - nodes, two records each: (minimum, link) then (maximum, escape). A link
//    with leafFlag set is a leaf, holding the triangle or the instance below
//    it; any other link is the node's first child, the one a walk descends to
//    when the ray meets its box. escape is where the walk goes when it misses
//    the box or has finished the node: the node's next sibling, or an
//    ancestor's, endLink past the last. A tree's root is its node 0, so a walk
//    is a loop over one index and needs no stack.
//  - instances, four records each: the three rows of the world-to-object
//    matrix, then (first node record of its bottom level, first triangle
//    record of it, id, mask).
//  - each referenced bottom level, copied whole: its nodes, then its
//    triangles, three records each: (v0, primitive index), (v1, geometry
//    index), (v2, flags), opaqueFlag set in flags for an opaque run.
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

// A tree over count leaves has 2 * count - 1 nodes: its inner nodes first, the
// root among them, then its leaves.
constexpr int nodeCountFor(int leafCount)
{
    return leafCount > 0 ? 2 * leafCount - 1 : 0;
}
} // namespace eacp::GPU::RayQueryFallback
