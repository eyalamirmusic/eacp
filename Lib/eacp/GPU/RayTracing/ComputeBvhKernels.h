#pragma once

#include "../Codegen/ComputeProgram.h"

// The kernels that build the compute fallback's acceleration structures on the
// GPU (ComputeAccelerationStructure.h): a linear BVH after Karras, "Maximizing
// Parallelism in the Construction of BVHs, Octrees, and k-d Trees" (2012). The
// leaves' boxes are written first - a bottom level's from its triangles, a
// top level's from its instances - then their centres' Morton codes are
// sorted (a bitonic sort, keys and leaf indices together, so equal keys order
// by leaf), each inner node finds its children from the sorted keys alone,
// and the boxes climb from the leaves with atomic min and max on
// order-preserving integer encodings of the floats: a thread stops climbing
// at the first node its box changes nothing in, since whoever made that node
// cover it climbs on. Last, every node is written as the two records
// RayQueryFallbackLayout.h describes, its escape link found by walking up.
//
// A refit keeps the sort and the hierarchy and redoes only the boxes. Every
// kernel fits WebGPU's defaults: five storage buffers at most, the stock
// 64-thread group, no workgroup memory.
namespace eacp::GPU::ComputeBvh
{
// One run's triangles into a bottom level's records: thread k reads triangle
// k of the run through its indices (none, 16-bit or 32-bit) and writes its
// three records and its box.
struct GatherTriangles final : ComputeProgram
{
    GatherTriangles() { compile(); }

    void define() override;

    Uniform<UIntInputBuffer> vertices;
    Uniform<UIntInputBuffer> indices;
    Uniform<UIntOutputBuffer> records;
    Uniform<OutputBuffer> boxes;
    Uniform<UInt> vertexWord;
    Uniform<UInt> strideWords;
    Uniform<UInt> indexMode;
    Uniform<UInt> firstIndex;
    Uniform<UInt> firstTriangle;
    Uniform<UInt> geometry;
    Uniform<UInt> flags;
    Uniform<UInt> triangleRecord;

    EACP_SHADER(vertices,
                indices,
                records,
                boxes,
                vertexWord,
                strideWords,
                indexMode,
                firstIndex,
                firstTriangle,
                geometry,
                flags,
                triangleRecord)
};

// A top level's instances: thread i copies instance i's world-to-object rows
// and ids into the scene's records and writes its world box, from its bottom
// level's root box (already copied into the scene) and its object-to-world
// rows. Thread 0 writes the header too.
struct PlaceInstances final : ComputeProgram
{
    PlaceInstances() { compile(); }

    void define() override;

    Uniform<UIntInputBuffer> inputs;
    Uniform<UIntOutputBuffer> scene;
    Uniform<OutputBuffer> boxes;
    Uniform<UInt> count;
    Uniform<UInt> nodeRecord;
    Uniform<UInt> instanceRecord;
    Uniform<UInt> lastRecord;

    EACP_SHADER(inputs, scene, boxes, count, nodeRecord, instanceRecord, lastRecord)
};

// Every node's box, and the scene's centre bounds after them, made empty.
struct ResetBounds final : ComputeProgram
{
    ResetBounds() { compile(); }

    void define() override;

    Uniform<AtomicBuffer> bounds;

    EACP_SHADER(bounds)
};

// The bounds of the leaves' centres, at entry `sceneEntry` of bounds.
struct CentreBounds final : ComputeProgram
{
    CentreBounds() { compile(); }

    void define() override;

    Uniform<InputBuffer> boxes;
    Uniform<AtomicBuffer> bounds;
    Uniform<UInt> sceneEntry;

    EACP_SHADER(boxes, bounds, sceneEntry)
};

// Each leaf's 30-bit Morton code and its index; the padding up to a power of
// two takes the largest key, so it sorts last.
struct MortonCodes final : ComputeProgram
{
    MortonCodes() { compile(); }

    void define() override;

    Uniform<InputBuffer> boxes;
    Uniform<AtomicBuffer> bounds;
    Uniform<UIntOutputBuffer> keys;
    Uniform<UIntOutputBuffer> leaves;
    Uniform<UInt> leafCount;
    Uniform<UInt> sceneEntry;

    EACP_SHADER(boxes, bounds, keys, leaves, leafCount, sceneEntry)
};

// One compare-exchange step of a bitonic sort over (key, leaf) pairs: thread t
// orders the pair `distance` apart in the run of `span` it falls in.
struct BitonicStep final : ComputeProgram
{
    BitonicStep() { compile(); }

    void define() override;

    Uniform<UIntOutputBuffer> keys;
    Uniform<UIntOutputBuffer> leaves;
    Uniform<UInt> distance;
    Uniform<UInt> span;

    EACP_SHADER(keys, leaves, distance, span)
};

// Inner node i's two children, from the sorted keys (Karras's algorithm), and
// their parent links; the root's parent is the end link.
struct Hierarchy final : ComputeProgram
{
    Hierarchy() { compile(); }

    void define() override;

    Uniform<UIntOutputBuffer> keys;
    Uniform<UIntOutputBuffer> children;
    Uniform<UIntOutputBuffer> parents;
    Uniform<UInt> leafCount;

    EACP_SHADER(keys, children, parents, leafCount)
};

// Leaf j's box into its node, then up through its ancestors.
struct Climb final : ComputeProgram
{
    Climb() { compile(); }

    void define() override;

    Uniform<InputBuffer> boxes;
    Uniform<UIntOutputBuffer> leaves;
    Uniform<UIntOutputBuffer> parents;
    Uniform<AtomicBuffer> bounds;
    Uniform<UInt> leafCount;

    EACP_SHADER(boxes, leaves, parents, bounds, leafCount)
};

// Node k's two records, from its box, its first child or its leaf, and its
// escape link, into `records` from record `firstRecord`.
struct WriteNodes final : ComputeProgram
{
    WriteNodes() { compile(); }

    void define() override;

    Uniform<AtomicBuffer> bounds;
    Uniform<UIntOutputBuffer> leaves;
    Uniform<UIntOutputBuffer> children;
    Uniform<UIntOutputBuffer> parents;
    Uniform<UIntOutputBuffer> records;
    Uniform<UInt> leafCount;
    Uniform<UInt> firstRecord;

    EACP_SHADER(bounds, leaves, children, parents, records, leafCount, firstRecord)
};

// Every kernel above, prepared once per Device (Device::perDevice).
struct Kernels
{
    void prepareOnce(Device& device);
    bool isValid() const;

    GatherTriangles gatherTriangles;
    PlaceInstances placeInstances;
    ResetBounds resetBounds;
    CentreBounds centreBounds;
    MortonCodes mortonCodes;
    BitonicStep bitonicStep;
    Hierarchy hierarchy;
    Climb climb;
    WriteNodes writeNodes;

    bool prepared = false;
};
} // namespace eacp::GPU::ComputeBvh
