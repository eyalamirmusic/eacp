#pragma once

#include "../Common.h"

#include "ShaderTypes.h"

#include "../Pipeline/VertexLayout.h"
#include "../Shader/ShaderSource.h"
#include "../Texture/Texture.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace eacp::GPU
{
enum class ExprKind
{
    Input, // index = attribute slot
    Varying, // index = varying slot
    Uniform, // index = field slot in the uniform block
    Constant, // value
    Construct, // args = components; of type Struct, members (structType)
    Swizzle, // args[0] = child, text = components
    Call, // text = the canonical (MSL) name
    Unary, // args = {child}; op
    Binary, // args = {lhs, rhs}; op, or text for the two shifts
    Compare, // args = {lhs, rhs}, text = the operator; yields a Bool
    Select, // args = {condition, whenTrue, whenFalse}
    // index = variable slot; on a private array, args = {clamped index}.
    // Impure: its value depends on the statements run before it.
    VarRead,
    Mul, // a matrix product: args = {left, right} in the order written
    // index = texture slot, args = {uv} or {uv, level}, or {uv, layer} on an
    // array slot; a comparison sample has text "compare" and the reference last
    Sample,
    Fetch, // index = texture slot, args = {coordinates}
    ThreadId, // index = component, or allComponents for the whole vector
    BufferRead, // index = buffer slot, args = {index}
    // index = buffer slot, args = {the first element's index}, type = the
    // vector. Read-only buffers only.
    BufferVectorRead,
    AtomicLoad, // index = buffer slot, args = {index}
    ArrayRead, // index = array slot, args = {index}
    LocalId, // index = component, like ThreadId
    GroupId, // index = component, like ThreadId
    GridExtent, // the dispatch's bound; index = component
    SharedRead, // index = slot, args = {index}
    SimdGroupIndex,
    BuiltIn, // index = the ShaderBuiltIn
    // index = texture slot, text = textureFunctionName, args = {coordinate,
    // the layer on a layered kind, then the function's own}, op = the
    // component a colour gather reads ('x'..'w')
    TextureFunction,
    // index = texture slot, text = "size", "levels" or "layers", args = {the
    // level} where a size names one
    TextureQuery,
    MatrixColumn, // args = {matrix, an Int index clamped to the columns}
    Override, // index = the override's id
    // index = the function, args = the arguments in order, a struct one being
    // its Construct
    FunctionCall,
    AccelerationStructure, // index = storage slot; a RayQuery operand only
    // index = the query, member = the RayQueryField, text = "committed" or
    // "candidate". Impure like a VarRead.
    RayQueryField
};

// Which stage may read one is stageOf's answer.
enum class ShaderBuiltIn
{
    FragmentCoordinate,
    VertexId,
    InstanceId,
    FrontFacing,
    SampleIndex,
    SampleMask,
    LocalIndex,
    GroupCount,
    SimdLaneIndex,
    SimdGroupSize
};

ShaderStage stageOf(ShaderBuiltIn which);
ValueType builtInType(ShaderBuiltIn which);

// WGSL's @interpolate(type, sampling). Flat takes First or Either only.
enum class InterpolationType : std::uint8_t
{
    Perspective,
    Linear,
    Flat
};

enum class InterpolationSampling : std::uint8_t
{
    Center,
    Centroid,
    Sample,
    First,
    Either
};

struct Interpolation
{
    InterpolationType type = InterpolationType::Perspective;
    InterpolationSampling sampling = InterpolationSampling::Center;

    static constexpr Interpolation
        perspective(InterpolationSampling sampling = InterpolationSampling::Center)
    {
        return {InterpolationType::Perspective, sampling};
    }

    static constexpr Interpolation
        linear(InterpolationSampling sampling = InterpolationSampling::Center)
    {
        return {InterpolationType::Linear, sampling};
    }

    static constexpr Interpolation
        flat(InterpolationSampling sampling = InterpolationSampling::First)
    {
        return {InterpolationType::Flat, sampling};
    }

    constexpr bool operator==(const Interpolation& other) const = default;
};

bool isFlatSampling(InterpolationSampling sampling);

// An integer varying is flat only.
bool isValidInterpolation(ValueType type, Interpolation interpolation);

Interpolation defaultInterpolation(ValueType type);

enum class BufferAccess
{
    Read,
    Write,
    Atomic
};

// Every access, Sampler included, takes its slot from one counter.
enum class TextureAccess
{
    Sample,
    Write,
    Read,
    ReadWrite,
    Sampler
};

bool isStorageAccess(TextureAccess access);

constexpr bool isStorageTextureFormat(TextureFormat format)
{
    switch (format)
    {
        case TextureFormat::BGRA8Unorm:
        case TextureFormat::RGBA8UnormSrgb:
        case TextureFormat::BGRA8UnormSrgb:
        case TextureFormat::RGB9E5Float:
        case TextureFormat::BC1RGBA:
        case TextureFormat::BC2RGBA:
        case TextureFormat::BC3RGBA:
        case TextureFormat::BC7RGBA:
        case TextureFormat::BC1RGBASrgb:
        case TextureFormat::BC2RGBASrgb:
        case TextureFormat::BC3RGBASrgb:
        case TextureFormat::BC7RGBASrgb:
        case TextureFormat::BC4RUnorm:
        case TextureFormat::BC4RSnorm:
        case TextureFormat::BC5RGUnorm:
        case TextureFormat::BC5RGSnorm:
        case TextureFormat::BC6HRGBUfloat:
            return false;
        default:
            return true;
    }
}

// Four components whatever the format holds, of the format's own scalar.
constexpr ValueType storageTexelType(TextureFormat format)
{
    switch (format)
    {
        case TextureFormat::R8Uint:
        case TextureFormat::RG8Uint:
        case TextureFormat::RGBA8Uint:
        case TextureFormat::R16Uint:
        case TextureFormat::RG16Uint:
        case TextureFormat::RGBA16Uint:
        case TextureFormat::R32Uint:
        case TextureFormat::RG32Uint:
        case TextureFormat::RGBA32Uint:
            return ValueType::UInt4;
        case TextureFormat::R8Sint:
        case TextureFormat::RG8Sint:
        case TextureFormat::RGBA8Sint:
        case TextureFormat::R16Sint:
        case TextureFormat::RG16Sint:
        case TextureFormat::RGBA16Sint:
        case TextureFormat::R32Sint:
        case TextureFormat::RG32Sint:
        case TextureFormat::RGBA32Sint:
            return ValueType::Int4;
        default:
            return ValueType::Float4;
    }
}

enum class TextureKind
{
    Texture2D,
    Cube,

    // Bound with RenderPass::setFragmentDepthTexture.
    Depth2D,

    // Sampled with a layer beside the coordinate.
    Texture2DArray,
    Depth2DArray,

    // Read only through the texture functions.
    Texture3D,
    CubeArray,
    DepthCube,
    DepthCubeArray
};

bool isLayered(TextureKind kind);
bool isDepth(TextureKind kind);
bool isCubeKind(TextureKind kind);

// Sample, Bias and Compare are fragment-stage only.
enum class TextureFunction
{
    Sample,
    Level,
    Bias,
    Grad,
    Compare,
    CompareLevel,
    Gather,
    GatherCompare,
    Load
};

bool usesImplicitDerivatives(TextureFunction function);
bool isComparisonFunction(TextureFunction function);

std::string_view textureFunctionName(TextureFunction function);
TextureFunction textureFunctionNamed(std::string_view name);

enum class GroupReduction
{
    Sum,
    Max,
    Min
};

enum class ReductionScope
{
    Group,
    Simd
};

// Storage is ordered within the group only.
enum class BarrierMemory
{
    Workgroup,
    Storage,
    WorkgroupAndStorage
};

enum class MemorySpace
{
    Shared,
    Buffer
};

using SimdMatrixMemory = MemorySpace;

// Every one yields the element's value from before it.
enum class AtomicOperation
{
    Add,
    Sub,
    Max,
    Min,
    And,
    Or,
    Xor,
    Exchange,
    CompareExchange
};

// Offset and row stride of a packed load count sixteen-bit elements. A packed
// fragment is an operand only, never stored or accumulated into.
enum class SimdMatrixElement
{
    Float,
    Half,
    BFloat16
};

inline constexpr int simdGroupWidth = 32;

inline constexpr int simdMatrixSize = 8;

enum class DispatchRank
{
    OneD,
    TwoD,
    ThreeD
};

// The component of a ThreadId, LocalId or GroupId node that is the whole vector.
inline constexpr int allComponents = -1;

enum class StatementKind
{
    // slot = variable, value = initial value; a private array's every element
    Declare,
    // slot = variable, value = what is assigned, index = the private-array
    // element (clamped) or -1
    Assign,
    If, // value = condition, body, elseBody
    Loop, // value = condition, body, continuing (or -1)
    Break,
    Continue,
    BreakIf, // value = condition; only the last statement of a continuing block
    Switch, // value = an Int or UInt selector, body = a block of Case statements
    Case, // slot = its labels (ShaderGraph::caseLabels), body
    Return,
    Discard,
    Store, // slot = storage slot, index, value
    // slot = storage slot, index = the first element's index, value = the vector
    VectorStore,
    // slot = texture slot, index, indexY, value; a storage texture's has
    // indexY = -1, index = the coordinates and layer = the layer or -1
    TextureStore,
    SharedStore, // slot = threadgroup-array slot, index, value
    Barrier, // barrier = the memory it orders
    // slot = the variable declared for the result, value, reduction, scope.
    // Every thread of the group reaches it or none.
    GroupReduce,
    SimdMatrixFill, // slot = the fragment, value = every element
    // slot = the fragment, memory / bufferSlot = where from, index = the
    // patch's first element, stride = its row stride, element
    SimdMatrixLoad,
    SimdMatrixStore, // the SimdMatrixLoad fields, the other way
    SimdMatrixMultiplyAdd, // slot += left * right, all three fragments
    // slot = the variable declared for the value from before the operation,
    // atomic, memory / bufferSlot / index = the element, value = the operand;
    // a CompareExchange adds compare and exchanged (a Bool variable it declares)
    Atomic,
    // value = the FunctionCall node, slot = the result's variable or -1. After
    // withFunctionsInlined: body = the inlined block, value = -1.
    Call,
    // slot = the query, stride = its AccelerationStructure node, value / index
    // = origin / direction, indexY / layer = tMin / tMax, compare = instance
    // mask, body = the candidate block or -1
    RayQuery,
    RayQueryCommit // slot = the query; only inside its candidate block
};

// Hit is the committed hit's alone.
enum class RayQueryField
{
    Hit,
    Distance,
    Barycentrics,
    PrimitiveIndex,
    GeometryIndex,
    InstanceId,
    FrontFace
};

ValueType rayQueryFieldType(RayQueryField field);

// Without candidates every triangle is forced opaque.
struct RayQueryDeclaration
{
    int accelerationStructure = -1;
    bool acceptFirstHit = false;
    bool cullBackFaces = false;
    bool hasCandidates = false;
    int candidateBlock = -1;
};

// Which fields carry meaning depends on the StatementKind.
struct Statement
{
    StatementKind kind = StatementKind::Assign;
    int slot = -1;
    int value = -1;
    int body = -1;
    int elseBody = -1;
    int continuing = -1;
    int index = -1;
    int indexY = -1;
    int layer = -1;
    int bufferSlot = -1;
    AtomicOperation atomic = AtomicOperation::Add;
    int compare = -1;
    int exchanged = -1;
    int record = -1; // Store: the record it is a component of, or -1
    int recordComponentsLeft = 0; // Store: the record's components after it
    GroupReduction reduction = GroupReduction::Sum;
    ReductionScope scope = ReductionScope::Group;
    int stride = -1;
    int left = -1;
    int right = -1;
    MemorySpace memory = MemorySpace::Shared;
    SimdMatrixElement element = SimdMatrixElement::Float;
    int member = -1; // Assign / Store of a struct: the field, -1 for the whole
    BarrierMemory barrier = BarrierMemory::Workgroup;
    bool uniformLoad = false; // Declare: value is a group-uniform SharedRead
};

// A RayQueryCandidates block holds a commit, and no jump.
enum class BlockRole
{
    Plain,
    LoopBody,
    Continuing,
    Cases,
    RayQueryCandidates
};

struct Block
{
    Vector<int> statements;
    BlockRole role = BlockRole::Plain;
};

struct CaseLabels
{
    Vector<std::int64_t> values;
    bool isDefault = false;
};

// Its elements are evaluated at the top of the shader body, so they may not
// read a mutable local.
struct ArrayConstant
{
    ValueType elementType = ValueType::Float;
    Vector<int> elements;
};

struct SharedArray
{
    ValueType elementType = ValueType::Float;
    int elements = 0;
    bool atomic = false;
};

// Which fields carry meaning depends on the ExprKind.
struct Expr
{
    ExprKind kind = ExprKind::Constant;
    ValueType type = ValueType::Float;
    int index = 0; // the slot, or a UInt Constant's value
    float value = 0.0f;
    char op = '+';
    std::string text;
    Vector<int> args;
    int sampler = -1; // TextureFunction: a sampler slot, -1 for the baked one
    int structType = -1;
    int member = -1; // a struct BufferRead or VarRead: a non-struct field
};

// structType names the struct of a ValueType::Struct member; offset is in
// WGSL's storage layout.
struct StructMember
{
    std::string name;
    ValueType type = ValueType::Float;
    int structType = -1;
    int offset = 0;
};

// A member at any depth, addressed from the outermost struct ("inner.x"), a
// nested struct before its own fields; owner is the struct declaring it.
struct StructField
{
    std::string path;
    ValueType type = ValueType::Float;
    int structType = -1;
    int offset = 0;
    int firstComponent = 0;
    int componentCount = 0;
    int owner = -1;
};

struct StructComponent
{
    int offset = 0;
    bool half = false;
};

// hostShareable is false where a Bool is in it at any depth. addStruct fills
// fields and components.
struct StructType
{
    std::string name;
    Vector<StructMember> members;
    int size = 0;
    int alignment = 1;
    bool hostShareable = true;
    Vector<StructField> fields;
    Vector<StructComponent> components;
};

// defaultBits holds the default as PipelineConstant::bits does.
struct OverrideDeclaration
{
    std::string name;
    ValueType type = ValueType::Float;
    bool hasDefault = false;
    std::uint32_t defaultBits = 0;
    int node = -1;
};

// The flags and moduleVariables count in the functions it calls.
struct FunctionDeclaration
{
    std::string name;
    Vector<int> parameters;
    ValueType returnType = ValueType::Bool;
    int returnStruct = -1;
    bool returnsValue = false;
    int body = -1;
    Vector<int> callees;
    bool writesStorage = false;
    bool readsMutableStorage = false;
    bool discards = false;
    bool usesSharedMemory = false;
    Vector<int> moduleVariables;
    bool isPure = false;
    bool isComplete = false;
};

struct FragmentOutput
{
    int node = -1;
    ValueType type = ValueType::Float4;
};

constexpr bool isFragmentOutputType(ValueType type)
{
    auto family = getValueFamily(type);
    auto numeric = family == ValueFamily::Float || family == ValueFamily::Int
                   || family == ValueFamily::UInt;

    return numeric && !isMatrix(type);
}

// Backend-agnostic shader IR, built by ShaderBuilder and read by the emitters.
class ShaderGraph
{
public:
    ShaderGraph();
    ~ShaderGraph();
    ShaderGraph(const ShaderGraph& other);
    ShaderGraph(ShaderGraph&& other) noexcept;
    ShaderGraph& operator=(const ShaderGraph& other);
    ShaderGraph& operator=(ShaderGraph&& other) noexcept;

    struct VaryingSlot
    {
        ValueType type = ValueType::Float;
        int sourceNode = -1;
        Interpolation interpolation;
    };

    struct Store
    {
        int slot = -1;
        int index = -1;
        int value = -1;
    };

    struct TextureStore
    {
        int slot = -1;
        int x = -1;
        int y = -1;
        int value = -1;
        int layer = -1;
    };

    int addInput(ValueType type);

    // Without a bufferIndex, the input is in buffer slot 1.
    int addInstanceInput(ValueType type);
    int addInstanceInput(ValueType type, int bufferIndex);
    int addVarying(ValueType type, int sourceNode);
    int addVarying(ValueType type, int sourceNode, Interpolation interpolation);
    int addUniform(ValueType type);

    // For reflection only; an unnamed slot's name is empty.
    void nameUniform(int slot, const std::string& name);
    void nameStorageBuffer(int slot, const std::string& name);
    void nameTexture(int slot, const std::string& name);
    const std::string& uniformName(int slot) const;
    const std::string& storageBufferName(int slot) const;
    const std::string& textureName(int slot) const;

    void setShaderName(const std::string& name);
    const std::string& shaderName() const;
    int addConstant(float value);

    // Rounds to the nearest half, ties to even.
    int addHalfConstant(float value);
    int addUIntConstant(unsigned value);
    int addIntConstant(int value);
    int addBoolConstant(bool value);
    int addConstruct(ValueType type, Vector<int> args);
    int addSwizzle(ValueType type, int child, std::string components);
    int addCall(ValueType type, std::string name, int argument);
    int addCall(ValueType type, std::string name, Vector<int> args);
    int addUnary(ValueType type, char op, int child);
    int addBinary(ValueType type, char op, int lhs, int rhs);

    // Only the two shifts.
    int addBinary(ValueType type, std::string op, int lhs, int rhs);

    int addCompare(std::string op, int lhs, int rhs);

    // Componentwise: type is a boolean of the operands' width.
    int addCompare(ValueType type, std::string op, int lhs, int rhs);
    int addSelect(ValueType type, int condition, int whenTrue, int whenFalse);
    int addMul(ValueType type, int left, int right);

    // Statements append to the innermost block pushBlock opened; a variable is
    // declared there.
    int addVariable(ValueType type, int initialValue);
    int addVarRead(int slot);
    void assign(int slot, int value);

    // The index, an Int or a UInt, is clamped into [0, size).
    int addArrayVariable(ValueType elementType, int size, int fill);
    int addVarElementRead(int slot, int index);
    void assignElement(int slot, int index, int value);

    // 0 for a plain variable.
    int variableArraySize(int slot) const;

    // WGSL's var<private>. Kernels only; opened at the top of define(),
    // outside every function, block and vertex stage.
    void beginModuleScope();
    void endModuleScope();
    bool isModuleVariable(int slot) const;
    bool hasModuleVariables() const;

    // Nested structs are added first; a second struct of a declared name has
    // to match it.
    int addStruct(const StructType& type);
    const StructType& structType(int id) const;
    int structCount() const;
    int addStructConstruct(int structType, const Vector<int>& members);

    int addStructZero(int structType);

    int addStructVariable(int structType, int initialValue);
    int addStructArrayVariable(int structType, int size, int fill);

    // -1 when the variable holds no struct.
    int variableStructType(int slot) const;

    // A second declaration of a name has to agree in type and default.
    int addOverride(const std::string& name, ValueType type);
    int addOverride(const std::string& name,
                    ValueType type,
                    std::uint32_t defaultBits);
    constexpr const Vector<OverrideDeclaration>& overrides() const
    {
        return overrideList;
    }

    // -1 when there is none.
    int findOverride(std::string_view name) const;

    // The element-member forms take an index clampVariableIndex returned.
    int clampVariableIndex(int slot, int index);
    int addVarMemberRead(int slot, int field);
    int addVarElementMemberRead(int slot, int index, int field);
    void assignMember(int slot, int field, int value);
    void assignElementMember(int slot, int index, int field, int value);

    // field -1 stores the element whole; only a Write slot is stored to.
    int addStructBuffer(BufferAccess access, int structType);
    int storageStructType(int slot) const;
    int addBufferMemberRead(int slot, int index, int field);
    void addMemberStore(int slot, int index, int field, int value);

    bool fitsField(int structType, int field, int value) const;

    int addZero(ValueType type);

    // index is an Int, clamped to the columns.
    int addMatrixColumn(int matrix, int index);

    int pushBlock(BlockRole role = BlockRole::Plain);
    void popBlock();

    void addIf(int condition, int body, int elseBody);
    void addLoop(int condition, int body, int continuing = -1);
    void addBreak();
    void addContinue();

    // Only as the last statement of a continuing block.
    void addBreakIf(int condition);

    // Cases go in a BlockRole::Cases block: no label twice, at most one default.
    void addCase(const CaseLabels& labels, int body);
    void addSwitch(int selector, int cases);
    const CaseLabels& caseLabels(int clause) const;
    int caseCount() const;

    void addReturn();

    // Fragment stage only.
    void addDiscard();

    // Not nested, not opened inside a block; only variable and control
    // statements, discard excepted.
    void beginVertexStage();
    void endVertexStage();

    // A body reads no built-in, vertex input, varying, thread index or constant
    // array, and calls only functions completed before it.
    int beginFunction(const std::string& name,
                      ValueType returnType,
                      int returnStruct,
                      bool returnsValue);
    int addParameter(ValueType type, int structType = -1);
    void endFunction(int result);

    // variable is -1 where the call is a FunctionCall node rather than a Call
    // statement.
    struct FunctionResult
    {
        int node = -1;
        int variable = -1;
    };

    FunctionResult addFunctionCall(int function, const Vector<int>& arguments);

    void addReturn(int value);

    const FunctionDeclaration& function(int id) const;
    int functionCount() const;
    constexpr int recordingFunctionId() const { return recordingFunction; }

    bool isCalledAsStatement(int id) const;

    // -1 where the variable is a stage's.
    int variableFunction(int slot) const;

    // What the CPU executor plans; a graph with no function is returned as is.
    ShaderGraph withFunctionsInlined() const;

    int addTexture(TextureSampling sampling = {});
    int addSample(int textureSlot, int uv);
    int addSample(int textureSlot, int uv, int level);

    int addCubeTexture(TextureSampling sampling = {});

    // The sample is a Float.
    int addDepthTexture(TextureSampling sampling = {});
    int addDepthSample(int textureSlot, int uv);

    // The sample is a Float on a depth array.
    int addArrayTexture(TextureSampling sampling = {});
    int addDepthArrayTexture(TextureSampling sampling = {});
    int addLayerSample(int textureSlot, int uv, int layer);

    // Of a depth slot declared with TextureCompare.
    int addCompareSample(int textureSlot, int uv, int reference);
    int addCompareSample(int textureSlot, int uv, int layer, int reference);

    int addBuiltIn(ShaderBuiltIn which);

    int addWritableTexture();
    void addTextureStore(int slot, int x, int y, int value);

    // A 2D, 2D-array or 3D kind; layer is -1 off an array. The load is the
    // format's storageTexelType.
    int addStorageTexture(TextureKind kind,
                          TextureFormat format,
                          TextureAccess access);
    int addStorageLoad(int slot, int coordinates, int layer);
    void addStorageStore(int slot, int coordinates, int layer, int value);

    int addFetch(int textureSlot, int coordinates);

    int addTextureOfKind(TextureKind kind, TextureSampling sampling = {});

    int addSampler(bool comparison);
    bool isComparisonSampler(int slot) const;

    // args: the coordinate, the layer on a layered kind, then the function's
    // own. samplerSlot -1 samples through the texture's own sampling.
    int addTextureFunction(int textureSlot,
                           TextureFunction function,
                           const Vector<int>& args,
                           int component = 0,
                           int samplerSlot = -1);

    // "size" at level (-1 for 0), or "levels" or "layers" with no level.
    int addTextureQuery(int textureSlot, const std::string& query, int level = -1);

    // Reading past the end is undefined.
    int addArray(ValueType elementType, Vector<int> elements);
    int addArrayRead(int slot, int index);

    // The first thread index asked for fixes the dispatch rank; the others
    // have to agree with it.
    int addThreadId();
    int addThreadPosition(int component);
    int addThreadPosition3(int component);

    int addThreadId2();
    int addThreadId3();
    int addStorageBuffer(BufferAccess access,
                         ValueType elementType = ValueType::Float);
    int addBufferRead(int slot, int index);

    // A read-only buffer only.
    int addBufferVectorRead(int slot, int firstElement, ValueType type);

    void addStore(int slot, int index, int value);

    void addVectorStore(int slot, int firstElement, int value);

    // Every component reads the record as it was before the first store ran.
    void addRecordStore(int slot,
                        const Vector<int>& indices,
                        const Vector<int>& components,
                        int record);

    // Returns variable slots, read with addVarRead: the element's value from
    // before, and whether a CompareExchange stored.
    struct AtomicVariables
    {
        int previous = -1;
        int exchanged = -1;
    };

    AtomicVariables addAtomic(AtomicOperation operation,
                              MemorySpace memory,
                              int slot,
                              int index,
                              int value,
                              int compare = -1);
    int addAtomicAdd(int bufferSlot, int index, int value);
    int addAtomicLoad(int bufferSlot, int index);

    // These fix the dispatch rank as the thread ids do.
    int addLocalId();
    int addLocalPosition(int component);
    int addLocalPosition3(int component);
    int addGroupId();
    int addGroupPosition(int component);
    int addGroupPosition3(int component);

    int addLocalId2();
    int addLocalId3();
    int addGroupId2();
    int addGroupId3();

    int addGridExtent(DispatchRank forRank, int component);
    int addSharedArray(ValueType elementType, int elements, bool atomic = false);
    int addSharedRead(int slot, int index);
    void addSharedStore(int slot, int index, int value);
    void addBarrier(BarrierMemory memory = BarrierMemory::Workgroup);

    // Returns a variable slot. The index has to be the same in every thread.
    int addWorkgroupUniformLoad(int slot, int index);

    // Returns a variable slot. Counts as a barrier, whichever the scope.
    int addGroupReduction(GroupReduction operation,
                          ValueType elementType,
                          int value,
                          ReductionScope scope = ReductionScope::Group);

    // Fill and load return a fragment slot, numbered apart from variables.
    int addSimdMatrixFill(int value);
    int addSimdMatrixLoad(SimdMatrixMemory memory,
                          int slot,
                          int index,
                          int stride,
                          SimdMatrixElement element = SimdMatrixElement::Float);
    void addSimdMatrixStore(
        int matrix, SimdMatrixMemory memory, int slot, int index, int stride);
    void addSimdMatrixMultiplyAdd(int accumulator, int left, int right);
    int addSimdGroupIndex();

    // Call order: declareRayQuery, then the candidate block between
    // begin/endRayQueryCandidates, then addRayQuery. Never inside a function.
    int addAccelerationStructure();
    bool isAccelerationStructure(int slot) const;
    int addAccelerationStructureNode(int slot);

    int declareRayQuery(const RayQueryDeclaration& declaration);
    int beginRayQueryCandidates(int query);
    void endRayQueryCandidates();
    int addRayQueryField(int query, RayQueryField field, bool candidate);
    void addRayQueryCommit(int query);

    struct RayOperands
    {
        int origin = -1;
        int direction = -1;
        int tMin = -1;
        int tMax = -1;
        int mask = -1;
    };

    void addRayQuery(int query, const RayOperands& ray);

    const RayQueryDeclaration& rayQuery(int query) const;
    int rayQueryCount() const;

    bool usesRayQueries() const;

    // Each acceleration structure becomes a read-only UInt buffer at its slot
    // (RayQueryFallbackLayout.h); a graph that traces nothing is returned as is.
    ShaderGraph withRayQueriesLowered() const;

    constexpr void setPosition(int node) { positionNode = node; }
    void setFragment(int node) { setFragmentOutput(0, node, ValueType::Float4); }

    // target is 0 to maxColorAttachments - 1.
    void setFragmentOutput(int target, int node, ValueType type);

    // depth is a Float, the sample mask a UInt ANDed with the rasterizer's.
    constexpr void setFragmentDepth(int node) { fragmentDepthNode = node; }
    constexpr void setSampleMask(int node) { sampleMaskNode = node; }

    // Discards the fragment where the node's value is below the threshold.
    constexpr void setDiscard(int node, float threshold)
    {
        discardNode = node;
        discardValue = threshold;
    }

    const Expr& expr(int node) const;
    int nodeCount() const;
    constexpr const Vector<ValueType>& inputs() const { return inputTypes; }
    constexpr const Vector<StepRate>& inputStepRates() const { return inputRates; }
    constexpr const Vector<int>& inputBufferIndices() const { return inputSlots; }
    constexpr const Vector<VaryingSlot>& varyings() const { return varyingSlots; }
    constexpr const Vector<ValueType>& uniforms() const { return uniformTypes; }
    int textureCount() const;

    TextureSampling textureSampling(int slot) const;

    TextureAccess textureAccess(int slot) const;

    TextureKind textureKind(int slot) const;

    // RGBA32Float for a WritableTexture2D.
    TextureFormat textureFormat(int slot) const;

    constexpr int position() const { return positionNode; }
    int fragment() const { return fragmentOutput(0).node; }

    // An unwritten target has node -1.
    FragmentOutput fragmentOutput(int target) const;

    // One past the highest target written.
    int fragmentOutputCount() const { return fragmentOutputList.size(); }

    bool writesFragmentOutput() const;

    constexpr int fragmentDepth() const { return fragmentDepthNode; }
    constexpr int sampleMask() const { return sampleMaskNode; }
    constexpr int discard() const { return discardNode; }
    constexpr float discardThreshold() const { return discardValue; }

    constexpr const Vector<BufferAccess>& storageBuffers() const
    {
        return storageSlots;
    }

    ValueType storageElementType(int slot) const;

    ValueType sharedElementType(int slot) const;

    constexpr const Vector<ArrayConstant>& arrays() const { return arrayConstants; }
    constexpr const Vector<Store>& stores() const { return storeList; }
    constexpr const Vector<TextureStore>& textureStores() const
    {
        return textureStoreList;
    }
    constexpr const Vector<SharedArray>& sharedArrays() const
    {
        return sharedArrayList;
    }

    // One entry per reduction, of either scope.
    constexpr const Vector<ValueType>& groupReductionTypes() const
    {
        return reductionTypes;
    }
    bool usesGroupReduction() const;

    constexpr const Vector<ValueType>& wholeGroupReductionTypes() const
    {
        return wholeGroupTypes;
    }

    // The group then has to be a whole number of SIMD groups.
    constexpr bool usesSimdReduction() const { return simdReductionUsed; }

    // The worst case over the backends, a vector element counting sixteen
    // bytes; padding between arrays is not counted.
    int threadgroupMemoryBytes() const;

    int simdMatrixCount() const;

    bool usesSimdGroups() const;

    SimdMatrixElement simdMatrixElement(int matrix) const;

    bool usesPackedSimdMatrix(SimdMatrixElement element) const;

    // A kernel that barriers gets no bounds guard and bounds its own stores.
    constexpr bool usesLocalId() const { return localIdUsed; }
    constexpr bool usesVertexId() const
    {
        return usesBuiltIn(ShaderBuiltIn::VertexId);
    }
    constexpr bool usesInstanceId() const
    {
        return usesBuiltIn(ShaderBuiltIn::InstanceId);
    }

    constexpr bool usesBuiltIn(ShaderBuiltIn which) const
    {
        return (builtInsUsed & builtInBit(which)) != 0u;
    }
    constexpr bool usesGroupId() const { return groupIdUsed; }
    constexpr bool usesBarrier() const { return barrierUsed; }

    // Any store, atomic or SIMD-group matrix makes the graph a kernel.
    bool isCompute() const;

    constexpr DispatchRank dispatchRank() const { return rank; }

    constexpr void setThreadGroupShape(ThreadGroupShape shape)
    {
        groupShape = shape;
    }

    // The shape set, or the stock one for the dispatch rank.
    ThreadGroupShape threadGroupShape() const;

    // Every statement recorded outside the vertex stage lands under it.
    static constexpr int rootBlock = 0;

    // -1 while nothing was recorded in the vertex stage.
    constexpr int vertexBlock() const { return vertexRootBlock; }

    bool isVertexVariable(int slot) const;

    const Statement& statement(int index) const;
    const Block& block(int index) const;
    int statementCount() const;
    int blockCount() const;
    constexpr const Vector<ValueType>& variables() const { return variableTypes; }
    bool hasStatements() const;

    bool hasStatementOf(StatementKind kind) const;

    bool usesHalf() const;

    bool usesHalfStorage() const;

    bool usesSampleRateShading() const;

    // Whether the node's value is the same wherever in the body it is read.
    bool isPure(int node) const;

private:
    friend class FunctionInliner;
    friend class RayQueryLowering;

    static constexpr std::uint32_t builtInBit(ShaderBuiltIn which)
    {
        return 1u << static_cast<std::uint32_t>(which);
    }

    void checkFunctionBody(FunctionDeclaration& declaration, int id) const;
    void checkFunctionBlock(FunctionDeclaration& declaration,
                            int id,
                            int block,
                            Vector<char>& seen) const;
    void checkFunctionNode(FunctionDeclaration& declaration,
                           int id,
                           int node,
                           Vector<char>& seen) const;

    int add(Expr node);
    int addStatement(Statement newStatement);
    int addVariableSlot(ValueType type);
    int clampedIndex(int index, int size);
    BlockRole innermostJumpTarget() const;
    bool isBlockOpen(int block) const;
    bool isInsideContinuing() const;
    bool areValidLabels(int selector, int cases) const;
    int addTextureSlot(TextureSampling sampling,
                       TextureAccess access,
                       TextureKind kind,
                       TextureFormat format = TextureFormat::RGBA32Float);

    int declareSimdMatrix(SimdMatrixElement element);
    int addIndexNode(ExprKind kind, DispatchRank forRank, int component);

    int declareOverride(const OverrideDeclaration& declaration);
    bool matchesDeclaredStruct(const StructType& declared,
                               const StructType& type) const;
    void addStructFields(StructType& target,
                         const StructType& source,
                         int sourceId,
                         const std::string& prefix,
                         int baseOffset) const;
    bool structHoldsHalf(int structId) const;
    ValueType memberLeafType(int structId, int field) const;

    bool purityOf(const Expr& node) const;
    bool readsImmutableStorage(const Expr& node) const;
    int findShared(const Expr& node) const;

    struct Caches;

    class SharingCaches
    {
    public:
        SharingCaches();
        ~SharingCaches();
        SharingCaches(const SharingCaches& other);
        SharingCaches(SharingCaches&& other) noexcept;
        SharingCaches& operator=(const SharingCaches& other);
        SharingCaches& operator=(SharingCaches&& other) noexcept;

        const Caches* find() const;
        Caches& get();

    private:
        static std::unique_ptr<Caches> copyOf(const SharingCaches& other);

        std::unique_ptr<Caches> caches;
    };

    SharingCaches sharing;
    Vector<char> pureFlags;

    Vector<Expr> nodes;
    Vector<ValueType> inputTypes;
    Vector<StepRate> inputRates;
    Vector<int> inputSlots;
    Vector<VaryingSlot> varyingSlots;
    Vector<ValueType> uniformTypes;
    Vector<std::string> uniformNames;
    std::string shaderNameText;
    Vector<std::string> storageNames;
    Vector<std::string> textureNames;
    Vector<BufferAccess> storageSlots;
    Vector<ValueType> storageElements;
    Vector<char> accelerationSlots;
    Vector<RayQueryDeclaration> rayQueryList;
    Vector<Store> storeList;
    Vector<TextureStore> textureStoreList;
    Vector<TextureSampling> textureSamplings;
    Vector<TextureAccess> textureAccesses;
    Vector<TextureKind> textureKinds;
    Vector<TextureFormat> textureFormats;
    Vector<ArrayConstant> arrayConstants;
    Vector<SharedArray> sharedArrayList;
    Vector<ValueType> reductionTypes;
    Vector<ValueType> wholeGroupTypes;
    bool simdReductionUsed = false;
    Vector<SimdMatrixElement> simdMatrixElementList;
    bool simdGroupIndexUsed = false;
    bool localIdUsed = false;
    std::uint32_t builtInsUsed = 0u;
    bool groupIdUsed = false;
    bool barrierUsed = false;
    bool atomicUsed = false;

    Vector<ValueType> variableTypes;
    Vector<char> vertexVariables;
    Vector<int> variableSizes;
    Vector<int> variableStructs;
    Vector<int> storageStructs;
    Vector<StructType> structTypes;
    Vector<OverrideDeclaration> overrideList;
    Vector<FunctionDeclaration> functionList;
    Vector<int> variableFunctions;
    Vector<char> moduleVariableFlags;
    bool recordingModuleScope = false;
    int recordingFunction = -1;
    Vector<int> blocksOpenOutsideFunction;
    bool vertexStageOutsideFunction = false;
    Vector<Statement> statementList;
    Vector<Block> blocks;
    Vector<CaseLabels> caseLabelList;
    Vector<int> openBlocks;
    int vertexRootBlock = -1;
    bool recordingVertexStage = false;
    DispatchRank rank = DispatchRank::OneD;
    ThreadGroupShape groupShape;
    bool rankFixed = false;
    int positionNode = -1;
    Vector<FragmentOutput> fragmentOutputList;
    int fragmentDepthNode = -1;
    int sampleMaskNode = -1;
    int discardNode = -1;
    float discardValue = 0.0f;
};
} // namespace eacp::GPU
