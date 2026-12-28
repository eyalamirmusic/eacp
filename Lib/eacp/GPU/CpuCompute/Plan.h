#pragma once

#include "Word.h"

#include <eacp/GPU/Codegen/OverrideValues.h>
#include <eacp/GPU/Codegen/ShaderGraph.h>
#include <eacp/GPU/Frame/ComputePass.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace eacp::GPU::CpuCompute
{
enum class Op : std::uint8_t
{
    Leaf,
    Construct,
    Swizzle,
    Select,
    CopyBits,
    NegF,
    NegI,
    BitNot,
    AddF,
    SubF,
    MulF,
    DivF,
    AddI,
    SubI,
    MulI,
    DivU,
    DivS,
    RemU,
    RemS,
    And,
    Or,
    Xor,
    EqMask,
    Shl,
    ShrU,
    ShrS,
    CmpF,
    CmpU,
    CmpS,
    MatVec,
    VecMat,
    MatMat,
    MatrixColumn,
    VariableElementRead,
    BufferRead,
    BufferVectorRead,
    StructRead,
    ArrayRead,
    SharedRead,
    AtomicLoad,
    UnaryMath,
    AbsS,
    MinF,
    MaxF,
    MinU,
    MaxU,
    MinS,
    MaxS,
    Pow,
    Atan2,
    Step,
    Clamp,
    Mix,
    Smoothstep,
    Fma,
    Dot,
    Length,
    Distance,
    Cross,
    Normalize,
    Reflect,
    Refract,
    FaceForward,
    Transpose,
    Determinant,
    All,
    Any,
    FloatFromU,
    FloatFromS,
    FloatFromMask,
    IntFromF,
    UIntFromF,
    IntFromMask,
    Helper
};

enum class HelperFunction : std::uint8_t
{
    Erf,
    Erfc,
    SaturatingTanh,
    UnpackHalf2,
    PackHalf2,
    ReadHalf,
    UnpackBFloat16x2,
    PackBFloat16x2,
    ReadBFloat16,
    ReadInt8,
    ReadUInt8,
    UnpackInt8x4,
    UnpackUInt8x4,
    UnpackInt4x4,
    UnpackUInt4x4,
    PackInt8x4,
    PackUInt8x4,
    QuantizeToF16,
    PackUnorm8x4,
    PackSnorm8x4,
    PackUnorm16x2,
    PackSnorm16x2,
    UnpackUnorm8x4,
    UnpackSnorm8x4,
    UnpackUnorm16x2,
    UnpackSnorm16x2,
    CountOneBits,
    ReverseBits,
    CountLeadingZeros,
    CountTrailingZeros,
    FirstLeadingBitUnsigned,
    FirstLeadingBitSigned,
    FirstTrailingBit,
    ExtractBitsUnsigned,
    ExtractBitsSigned,
    InsertBits
};

enum class Relation : std::uint8_t
{
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    Equal,
    NotEqual
};

enum class MathFunction : std::uint8_t
{
    Sin,
    Cos,
    Tan,
    Asin,
    Acos,
    Atan,
    Sinh,
    Cosh,
    Tanh,
    Asinh,
    Acosh,
    Atanh,
    Exp,
    Exp2,
    Log,
    Log2,
    Log10,
    Sqrt,
    Rsqrt,
    Floor,
    Ceil,
    Trunc,
    Round,
    Fract,
    Sign,
    Abs
};

// targetBatchLanes 1 (PlanOptions {1}) keeps one group per batch, the smallest
// workspace. Overrides the kernel refuses leave the plan invalid.
struct PlanOptions
{
    static constexpr int defaultBatchLanes = 1024;
    static constexpr std::size_t defaultBatchBytes = 192 * 1024;

    int targetBatchLanes = defaultBatchLanes;
    std::size_t maxBatchBytes = defaultBatchBytes;
    OverrideValues overrides;
};

class Plan
{
public:
    static constexpr int maxSlots = ComputePass::portableBufferSlots;

    // The uniforms tightly packed, a word per scalar.
    static constexpr int maxUniformWords = 1024;

    struct Node
    {
        Op op = Op::Leaf;
        std::uint8_t sub = 0;
        std::uint8_t components = 1;
        std::uint8_t order = 0;
        std::uint8_t rows = 0;
        std::uint8_t columns = 0;
        std::array<std::uint8_t, 4> swizzle {};
        int argBegin = 0;
        int argCount = 0;
        int immediate = -1;
        std::uint32_t scratch = 0;
        bool used = false;

        // A buffer read whose index is lane 0's plus lane * rampScale.
        bool ramp = false;
        Word rampScale = 0;

        bool invariantDivisor = false;
        bool roundsToHalf = false;

        // The first flat struct component a field read reads.
        int component = 0;
    };

    struct Step
    {
        StatementKind kind = StatementKind::Assign;
        int value = -1;
        int index = -1;
        int slot = -1;
        int buffer = -1;
        int body = -1;
        int elseBody = -1;
        int continuing = -1;
        int scheduleBegin = 0;
        int scheduleEnd = 0;
        bool bodiesJumpOut = false;

        // isDefault: a Case that is the default clause, a Switch that has one.
        int caseLabelBegin = 0;
        int caseLabelCount = 0;
        bool isDefault = false;
        GroupReduction reduction = GroupReduction::Sum;
        ReductionScope scope = ReductionScope::Group;
        ValueType type = ValueType::Float;
        int stride = -1;
        int left = -1;
        int right = -1;
        SimdMatrixMemory memory = SimdMatrixMemory::Shared;
        SimdMatrixElement element = SimdMatrixElement::Float;

        AtomicOperation atomic = AtomicOperation::Add;
        int compare = -1;
        int exchanged = -1;

        // A ramp store (as Node::ramp) that never writes one element twice.
        bool ramp = false;
        Word rampScale = 0;

        // The first flat struct component a field write writes.
        int component = 0;

        // The vector a Store writes one component of, or -1.
        int record = -1;
    };

    struct BlockRange
    {
        int begin = 0;
        int end = 0;
    };

    struct Range
    {
        int begin = 0;
        int end = 0;
    };

    struct ArrayLayout
    {
        int elementBegin = 0;
        int elementCount = 0;
        int components = 1;
        std::uint32_t storage = 0;
        Range schedule;
        bool used = false;
    };

    // Element e, component c is the row storage + (e * components + c) * stride.
    struct Variable
    {
        int components = 1;
        int elements = 1;
        bool isArray = false;
        std::uint32_t storage = 0;
    };

    // Element e, component c is the word storage + e * components + c, per group.
    struct SharedLayout
    {
        int elements = 0;
        int components = 1;
        std::uint32_t storage = 0;
    };

    struct LeafNode
    {
        int node = -1;
        int index = 0;
    };

    struct ConstantNode
    {
        int node = -1;
        Word word = 0;
    };

    using Options = PlanOptions;

    explicit Plan(const ShaderGraph& graph, Options options = {});

    constexpr bool isValid() const { return failure.empty(); }
    constexpr const std::string& reason() const { return failure; }

    // Unique to each plan built and shared by its copies.
    constexpr std::uint64_t serial() const { return planSerial; }

    constexpr DispatchRank rank() const { return dispatchRank; }
    constexpr ThreadGroupShape groupShape() const { return shape; }

    constexpr int lanes() const { return laneCount; }
    constexpr int groupsPerBatch() const { return groupsInBatch; }
    constexpr int batchLanes() const { return laneCount * groupsInBatch; }
    constexpr int laneStride() const { return stride; }

    static constexpr int alignLanes(int lanes)
    {
        constexpr auto alignment = 16;
        return (lanes + alignment - 1) / alignment * alignment;
    }

    constexpr bool guardsBounds() const { return boundsGuard; }

    constexpr int storageSlotCount() const { return slotCount; }
    BufferAccess access(int slot) const;
    ValueType element(int slot) const;
    bool referencesSlot(int slot) const;

    // Bytes, 0 for a slot that is not a struct; component c of element e is at
    // byte e * stride + structComponents(slot)[c].offset.
    int structStride(int slot) const;
    std::span<const StructComponent> structComponents(int slot) const;

    int uniformCount() const;
    ValueType uniformType(int slot) const;

    // In words, into a block of uniformBlockWords() packed in slot order.
    int uniformOffset(int slot) const;
    constexpr int uniformBlockWords() const { return uniformWordCount; }

    std::size_t footprintBytes() const;
    constexpr std::size_t totalWords() const { return wordCount; }

    const Node& node(int id) const { return nodes[id]; }
    int argument(const Node& node, int which) const
    {
        return arguments[node.argBegin + which];
    }

    constexpr const Vector<int>& schedule() const { return scheduleList; }

    // Nodes every lane computes alike: once per dispatch, and once per group.
    constexpr const Range& dispatchSchedule() const { return dispatchRange; }
    constexpr const Range& groupSchedule() const { return groupRange; }

    int stepCount() const;
    const Step& step(int id) const { return steps[id]; }
    int blockCount() const { return blocks.size(); }
    const BlockRange& block(int id) const { return blocks[id]; }
    int blockStep(int position) const { return blockSteps[position]; }
    constexpr int rootBlock() const { return 0; }
    Word caseLabel(int position) const { return caseLabelWords[position]; }

    constexpr const Vector<ArrayLayout>& arrays() const { return arrayLayouts; }
    int arrayElement(const ArrayLayout& array, int which) const;

    constexpr const Vector<Variable>& variables() const { return variableLayouts; }
    constexpr const Vector<ConstantNode>& constants() const { return constantNodes; }
    constexpr const Vector<LeafNode>& uniformNodes() const { return uniformLeaves; }
    constexpr const Vector<LeafNode>& extentNodes() const { return extentLeaves; }
    constexpr const Vector<LeafNode>& threadIdNodes() const
    {
        return threadIdLeaves;
    }
    constexpr const Vector<LeafNode>& groupIdNodes() const { return groupIdLeaves; }
    constexpr const Vector<int>& simdGroupIndexNodes() const
    {
        return simdGroupLeaves;
    }

    // Indexed by ShaderBuiltIn.
    constexpr const Vector<LeafNode>& builtInNodes() const { return builtInLeaves; }

    constexpr const Vector<SharedLayout>& sharedArrays() const
    {
        return sharedLayouts;
    }
    constexpr std::uint32_t sharedWords() const { return sharedOffset; }
    constexpr int sharedWordCount() const { return sharedCount; }

    constexpr std::uint32_t reductionScratch() const { return reductionOffset; }

    // A fragment is a dense row-major 8x8 per SIMD group, at fragment(f, g).
    static constexpr int fragmentElements = simdMatrixSize * simdMatrixSize;

    constexpr int simdGroupCount() const
    {
        return (laneCount + simdGroupWidth - 1) / simdGroupWidth;
    }

    constexpr std::uint32_t fragment(int which, int simdGroup) const
    {
        return fragmentOffset
               + static_cast<std::uint32_t>((which * simdGroupCount() + simdGroup)
                                            * fragmentElements);
    }

    constexpr std::uint32_t fragmentWords() const { return fragmentOffset; }
    constexpr int fragmentWordCount() const { return fragmentCount; }

    constexpr int maskFrameCount() const { return 1 + 2 * nesting; }
    constexpr std::uint32_t maskFrame(int frame) const
    {
        return maskOffset + static_cast<std::uint32_t>(frame * stride);
    }

    constexpr std::uint32_t localCoordinates(int axis) const
    {
        return localOffset + static_cast<std::uint32_t>(axis * stride);
    }

    constexpr std::uint32_t realLanes() const { return realLaneOffset; }

    // Per lane: its group within the batch, and groupInBatch * shape.x + local x.
    constexpr std::uint32_t groupInBatch() const { return groupInBatchOffset; }
    constexpr std::uint32_t batchX() const { return batchXOffset; }

private:
    friend class PlanBuilder;

    Plan() = default;

    void build(const ShaderGraph& graph, const Options& options);
    bool fitsBatchBudget(const Options& options) const;

    std::string failure;
    std::uint64_t planSerial = 0;
    DispatchRank dispatchRank = DispatchRank::OneD;
    ThreadGroupShape shape;
    int laneCount = 0;
    int groupsInBatch = 1;
    int stride = 0;
    bool boundsGuard = true;

    int slotCount = 0;
    std::array<BufferAccess, maxSlots> slotAccess {};
    std::array<ValueType, maxSlots> slotElement {};
    std::array<bool, maxSlots> slotReferenced {};
    std::array<int, maxSlots> slotStructStride {};
    std::array<Range, maxSlots> slotStructComponents {};
    Vector<StructComponent> structComponentList;
    Vector<ValueType> uniformTypes;
    Vector<int> uniformOffsets;
    int uniformWordCount = 0;

    Vector<Node> nodes;
    Vector<int> arguments;
    Vector<int> scheduleList;
    Range dispatchRange;
    Range groupRange;
    Vector<Step> steps;
    Vector<BlockRange> blocks;
    Vector<int> blockSteps;
    Vector<Word> caseLabelWords;
    Vector<ArrayLayout> arrayLayouts;
    Vector<int> arrayElements;
    Vector<Variable> variableLayouts;
    Vector<ConstantNode> constantNodes;
    Vector<LeafNode> uniformLeaves;
    Vector<LeafNode> extentLeaves;
    Vector<LeafNode> threadIdLeaves;
    Vector<LeafNode> groupIdLeaves;
    Vector<int> simdGroupLeaves;
    Vector<LeafNode> builtInLeaves;
    Vector<SharedLayout> sharedLayouts;

    int nesting = 0;
    int sharedCount = 0;
    std::uint32_t sharedOffset = 0;
    std::uint32_t reductionOffset = 0;
    std::uint32_t fragmentOffset = 0;
    int fragmentCount = 0;
    std::uint32_t maskOffset = 0;
    std::uint32_t localOffset = 0;
    std::uint32_t realLaneOffset = 0;
    std::uint32_t groupInBatchOffset = 0;
    std::uint32_t batchXOffset = 0;
    std::size_t wordCount = 0;
};
} // namespace eacp::GPU::CpuCompute
