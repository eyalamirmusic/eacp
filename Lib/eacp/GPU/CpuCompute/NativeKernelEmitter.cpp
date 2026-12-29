#include "NativeKernelEmitter.h"

#include "Lanes.h"
#include "NativeKernelBlocks.h"
#include "NativeNames.h"
#include "NativeSourceText.h"
#include "Plan.h"

#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Hash.h>
#include <eacp/Core/Utils/Strings.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace eacp::GPU::CpuCompute
{
namespace
{
constexpr auto memberIndent = NativeSourceBlock::indentWidth;
constexpr auto constructorIndent = 2 * NativeSourceBlock::indentWidth;
constexpr auto runIndent = NativeSourceBlock::indentWidth;

enum class OperationForm
{
    Infix,
    Prefix,
    Member,
    Call
};

struct OperationSpelling
{
    Op op;
    OperationForm form;
    std::string_view text;
    std::string_view name;
};

constexpr OperationSpelling operationSpellings[] = {
    {Op::AddF, OperationForm::Infix, "+", "sum"},
    {Op::AddI, OperationForm::Infix, "+", "sum"},
    {Op::SubF, OperationForm::Infix, "-", "difference"},
    {Op::SubI, OperationForm::Infix, "-", "difference"},
    {Op::MulF, OperationForm::Infix, "*", "product"},
    {Op::MulI, OperationForm::Infix, "*", "product"},
    {Op::DivF, OperationForm::Infix, "/", "quotient"},
    {Op::And, OperationForm::Infix, "&", "both"},
    {Op::Or, OperationForm::Infix, "|", "either"},
    {Op::Xor, OperationForm::Infix, "^", "toggled"},
    {Op::NegF, OperationForm::Prefix, "-", "negated"},
    {Op::NegI, OperationForm::Prefix, "-", "negated"},
    {Op::BitNot, OperationForm::Prefix, "~", "inverted"},
    {Op::FloatFromU, OperationForm::Member, "toFloat", "converted"},
    {Op::FloatFromS, OperationForm::Member, "toFloat", "converted"},
    {Op::IntFromF, OperationForm::Member, "toSigned", "converted"},
    {Op::UIntFromF, OperationForm::Member, "toUnsigned", "converted"},
    {Op::MinF, OperationForm::Call, "F32::fmin", "least"},
    {Op::MaxF, OperationForm::Call, "F32::fmax", "greatest"},
    {Op::MinS, OperationForm::Call, "I32::min", "least"},
    {Op::MaxS, OperationForm::Call, "I32::max", "greatest"},
    {Op::MinU, OperationForm::Call, "U32::min", "least"},
    {Op::MaxU, OperationForm::Call, "U32::max", "greatest"},
    {Op::Pow, OperationForm::Call, "esimd::pow", "power"},
    {Op::Atan2, OperationForm::Call, "esimd::atan2", "angle"},
    {Op::Step, OperationForm::Call, "step", "stepped"},
    {Op::Clamp, OperationForm::Call, "clamp", "clamped"},
    {Op::Smoothstep, OperationForm::Call, "smoothstep", "smoothed"},
    {Op::Fma, OperationForm::Call, "fusedMultiplyAdd", "fused"},
};

struct MathSpelling
{
    MathFunction function;
    std::string_view text;
    std::string_view name;
};

constexpr MathSpelling mathSpellings[] = {
    {MathFunction::Abs, "F32::abs", "magnitude"},
    {MathFunction::Floor, "F32::floor", "roundedDown"},
    {MathFunction::Ceil, "F32::ceil", "roundedUp"},
    {MathFunction::Trunc, "F32::trunc", "truncated"},
    {MathFunction::Round, "roundHalfAway", "rounded"},
    {MathFunction::Fract, "fract", "fraction"},
    {MathFunction::Sign, "sign", "signOf"},
    {MathFunction::Sqrt, "F32::sqrt", "root"},
    {MathFunction::Rsqrt, "inverseSqrt", "inverseRoot"},
    {MathFunction::Sin, "esimd::fastSin", "sine"},
    {MathFunction::Cos, "esimd::fastCos", "cosine"},
    {MathFunction::Tan, "esimd::tan", "tangent"},
    {MathFunction::Atan, "esimd::atan", "angle"},
    {MathFunction::Tanh, "esimd::tanh", "hyperbolicTangent"},
    {MathFunction::Exp, "esimd::exp", "exponential"},
    {MathFunction::Exp2, "esimd::exp2", "powerOfTwo"},
    {MathFunction::Log, "esimd::log", "logarithm"},
    {MathFunction::Log2, "esimd::log2", "logarithm"},
    {MathFunction::Log10, "esimd::log10", "logarithm"},
};

struct RelationSpelling
{
    Relation relation;
    std::string_view text;
    std::string_view name;
};

constexpr RelationSpelling relationSpellings[] = {
    {Relation::Less, "<", "isLess"},
    {Relation::LessEqual, "<=", "isAtMost"},
    {Relation::Greater, ">", "isGreater"},
    {Relation::GreaterEqual, ">=", "isAtLeast"},
    {Relation::Equal, "==", "isEqual"},
    {Relation::NotEqual, "!=", "isDifferent"},
};

struct AtomicSpelling
{
    AtomicOperation operation;
    std::string_view text;
};

constexpr AtomicSpelling atomicSpellings[] = {
    {AtomicOperation::Add, "atomicAdd"},
    {AtomicOperation::Sub, "atomicSub"},
    {AtomicOperation::And, "atomicAnd"},
    {AtomicOperation::Or, "atomicOr"},
    {AtomicOperation::Xor, "atomicXor"},
    {AtomicOperation::Exchange, "atomicExchange"},
};

constexpr auto componentNames = std::string_view {"xyzw"};

struct StatementDescription
{
    StatementKind kind;
    std::string_view text;
};

constexpr StatementDescription statementDescriptions[] = {
    {StatementKind::Switch, "a switch"},
    {StatementKind::SharedStore, "threadgroup memory"},
    {StatementKind::Barrier, "a barrier"},
    {StatementKind::GroupReduce, "a group reduction"},
};

struct ExpressionDescription
{
    ExprKind kind;
    std::string_view text;
};

constexpr ExpressionDescription expressionDescriptions[] = {
    {ExprKind::Construct, "a struct"},
    {ExprKind::Compare, "a comparison of two Bools"},
    {ExprKind::VarRead, "a private array or a struct variable"},
    {ExprKind::Mul, "a matrix product"},
    {ExprKind::BufferRead, "a struct record"},
    {ExprKind::ArrayRead, "a constant array"},
    {ExprKind::LocalId, "the local id"},
    {ExprKind::GroupId, "the group id"},
    {ExprKind::GridExtent, "the grid extent"},
    {ExprKind::SharedRead, "threadgroup memory"},
    {ExprKind::SimdGroupIndex, "the SIMD group index"},
    {ExprKind::BuiltIn, "a built-in value"},
    {ExprKind::MatrixColumn, "a matrix column"},
    {ExprKind::Override, "a pipeline override"},
};

struct ConstantName
{
    double value;
    std::string_view text;
};

constexpr auto unnamedConstant = std::string_view {"constant"};

constexpr ConstantName constantNames[] = {
    {0.0, "zero"},
    {0.5, "half"},
    {1.0, "one"},
    {2.0, "two"},
    {3.0, "three"},
    {4.0, "four"},
    {5.0, "five"},
    {6.0, "six"},
    {7.0, "seven"},
    {8.0, "eight"},
    {9.0, "nine"},
    {10.0, "ten"},
};

template <typename Table, typename Key, typename Member>
auto* findIn(const Table& table, Key key, Member member)
{
    auto found = std::ranges::find(table, key, member);
    return found != std::ranges::end(table) ? &*found : nullptr;
}

std::string describeStatement(StatementKind kind)
{
    const auto* found =
        findIn(statementDescriptions, kind, &StatementDescription::kind);
    return std::string {found != nullptr ? found->text : "an unknown statement"};
}

std::string describeExpression(const Expr& expr)
{
    if (expr.kind == ExprKind::Call)
        return Strings::format("the function {}", expr.text);

    if (expr.kind == ExprKind::Unary || expr.kind == ExprKind::Binary)
        return Strings::format("the operator {} on {}",
                               expr.text.empty() ? std::string(1, expr.op)
                                                 : expr.text,
                               typeName(expr.type));

    const auto* found =
        findIn(expressionDescriptions, expr.kind, &ExpressionDescription::kind);
    return std::string {found != nullptr ? found->text : "an unknown expression"};
}

bool isWordType(ValueType type)
{
    return type == ValueType::Float || type == ValueType::Int
           || type == ValueType::UInt;
}

bool isLaneType(ValueType type)
{
    return isWordType(type) || type == ValueType::Bool;
}

bool isFloat32Vector(ValueType type)
{
    return type == ValueType::Float2 || type == ValueType::Float3
           || type == ValueType::Float4;
}

bool isWordFamily(ValueType type)
{
    return getValueFamily(type) == ValueFamily::Float || isSignedInteger(type)
           || isUnsignedInteger(type);
}

bool isLaneVector(ValueType type)
{
    return isWordFamily(type) && !isMatrix(type) && componentCount(type) > 1;
}

// The type of a lane vector's components; any other type is its own.
ValueType getElementType(ValueType type)
{
    if (!isLaneVector(type))
        return type;

    if (isFloat32Vector(type))
        return ValueType::Float;

    return isSignedInteger(type) ? ValueType::Int : ValueType::UInt;
}

std::string_view getTypeSuffix(ValueType type)
{
    if (type == ValueType::Float)
        return "Float";

    return type == ValueType::Int ? "Signed" : "Unsigned";
}

std::string getVectorName(ValueType type)
{
    switch (type)
    {
        case ValueType::Float:
            return "F32";
        case ValueType::Int:
            return "I32";
        case ValueType::UInt:
            return "U32";
        case ValueType::Float2:
            return "Float2Lanes";
        case ValueType::Float3:
            return "Float3Lanes";
        case ValueType::Float4:
            return "Float4Lanes";
        case ValueType::Int2:
            return "Int2Lanes";
        case ValueType::Int3:
            return "Int3Lanes";
        case ValueType::Int4:
            return "Int4Lanes";
        case ValueType::UInt2:
            return "UInt2Lanes";
        case ValueType::UInt3:
            return "UInt3Lanes";
        case ValueType::UInt4:
            return "UInt4Lanes";
        default:
            return "Mask";
    }
}

NativeLaneType describeType(ValueType type)
{
    return {getVectorName(type),
            getVectorName(getElementType(type)),
            isLaneVector(type) ? componentCount(type) : 1};
}

std::string_view getVectorReader(ValueType type)
{
    if (type == ValueType::Float2)
        return "gatherTwoActive";

    return type == ValueType::Float3 ? "gatherThreeActive" : "gatherFourActive";
}

// The template argument is left out where it is the default.
std::string getReader(std::string_view function,
                      ValueType type,
                      ValueType defaultType = ValueType::Float)
{
    return type == defaultType
               ? std::string {function}
               : Strings::format("{}<{}>", function, getVectorName(type));
}

std::string getFloatLiteral(Word word)
{
    auto text = Strings::shortestRoundTrip(Lanes::toFloat(word));

    if (text.find_first_of(".e") == std::string::npos)
        text += ".0";

    return text + "f";
}

std::string getIntLiteral(std::int32_t value)
{
    if (value == std::numeric_limits<std::int32_t>::min())
        return Strings::format("{} - 1", value + 1);

    return std::to_string(value);
}

std::string getConstantText(ValueType type, Word word)
{
    if (type == ValueType::Bool)
        return Strings::format("leadingLanes({})", word != 0 ? "laneCount" : "0");

    if (type == ValueType::Int)
        return Strings::format("I32::broadcast({})",
                               getIntLiteral(Lanes::toSigned(word)));

    if (type == ValueType::UInt)
        return Strings::format("U32::broadcast({}u)", word);

    if (!std::isfinite(Lanes::toFloat(word)))
        return Strings::format("F32::fromBits(U32::broadcast({}u))", word);

    return Strings::format("F32::broadcast({})", getFloatLiteral(word));
}

std::string getConstantName(ValueType type, Word word)
{
    if (type == ValueType::Bool)
        return word != 0 ? "everyLane" : "noLane";

    auto value = double {};

    if (type == ValueType::Float)
        value = Lanes::toFloat(word);
    else if (type == ValueType::Int)
        value = Lanes::toSigned(word);
    else
        value = word;

    const auto* found =
        findIn(constantNames, std::fabs(value), &ConstantName::value);

    if (found == nullptr)
        return std::string {unnamedConstant};

    auto name = std::string {found->text};
    return std::signbit(value) ? "minus" + Strings::capitalize(name) : name;
}

Word getConstantWord(const Expr& expr)
{
    if (expr.type == ValueType::Float)
        return Lanes::toWord(expr.value);

    return static_cast<Word>(expr.index);
}

NativeExpression makeText(std::string text)
{
    return {{}, {std::move(text)}};
}

// The lanes running a block, as a mask variable of the generated code. A block
// entered under a condition that is the same in every lane shares the frame
// around it.
struct LaneFrame
{
    std::string mask;
    LaneFrame* parent = nullptr;

    // Every lane of the register that is a thread, so nothing needs the mask.
    bool isWhole = false;

    bool isLoop = false;

    // In a loop with a continue, the lanes still in the loop; `mask` then has
    // those still in the iteration.
    std::string looping {};

    // The C++ jump that skips everything the frame's lanes have left to run.
    std::string exit {};

    // Lanes have left since the last check that any remain.
    bool hasShrunk = false;
};

// The threads of one call of the generated run(). Block needs a kernel that
// runsInBlocks.
enum class RunLength
{
    Register,
    Block
};

struct KernelExport
{
    std::uint64_t identity = 0;
    std::string setName;
};

NativeSourceBlock describeKernelSet(std::string_view setName)
{
    auto text = NativeSourceBlock {0};
    text.add("namespace eacp::GPU::CpuCompute::GeneratedKernelSets");
    text.add("{");
    text.add(Strings::format("struct {};", setName));
    text.add("} // namespace eacp::GPU::CpuCompute::GeneratedKernelSets");
    return text;
}

class NativeKernelEmitter
{
public:
    NativeKernelEmitter(const ShaderGraph& graphToRead,
                        const Plan& planToRead,
                        const NativeKernelName& nameToUse,
                        const std::optional<KernelExport>& exportToAdd,
                        RunLength lengthToRun)
        : graph(graphToRead)
        , plan(planToRead)
        , name(nameToUse)
        , kernelExport(exportToAdd)
        , runLength(lengthToRun)
    {
    }

    NativeKernelSource emit();

private:
    struct NamedConstant
    {
        ValueType type = ValueType::Float;
        Word word = 0;
        std::string name;
        bool usedByConstructor = false;
        bool usedByRun = false;
    };

    struct NamedDivisor
    {
        ExprKind kind = ExprKind::Constant;
        int index = 0;
        std::string name;
    };

    struct Resource
    {
        std::string name;
        bool used = false;
    };

    // One without an initializer is assigned in the constructor's body.
    struct Member
    {
        std::string type;
        std::string name;
        std::string initializer;
    };

    // The frame is the block's that declared it, null outside that block.
    struct Local
    {
        std::string name;
        const LaneFrame* frame = nullptr;
    };

    // Of what the constructor computes, run() can name only the members.
    enum class Holder
    {
        Variable,
        Member
    };

    // A value the generated code can name again, while the local variables it was
    // computed from are not assigned.
    struct KnownValue
    {
        NativeExpression expression;
        std::string name;
        int scope = 0;
        Holder holder = Holder::Variable;
    };

    // The name is what a variable holding the value is called.
    struct Operation
    {
        std::string_view name;
        NativeExpression value;
    };

    void refuse(std::string_view construct);
    bool isRefused() const { return !reason.empty(); }

    void checkDispatch();
    void nameResources();
    void emitConstructor();
    void emitRun();

    bool isInBlocks() const { return runLength == RunLength::Block; }
    void nameBlock();
    void arrangeBlock();

    // The generated code for the register's first thread and its active lanes.
    std::string threadText() const;
    std::string activeLanesText() const;
    std::string runParameters() const;

    void declareValue(const std::string& variable,
                      ValueType type,
                      const NativeExpression& value);
    void addStore(const NativeExpression& store);

    // True when the generated block ends by jumping past the code after it.
    bool emitBlock(int block, LaneFrame& frame, bool frameOutlivesBlock);
    bool emitSteps(int block, LaneFrame& frame, bool frameOutlivesBlock);
    void emitStep(const Plan::Step& step, LaneFrame& frame);
    bool emitSchedule(const Plan::Step& step);
    void checkStore(const Plan::Step& step);
    void emitStore(const Plan::Step& step, LaneFrame& frame);
    void emitVectorStore(const Plan::Step& step, int vector, LaneFrame& frame);
    void emitAtomic(const Plan::Step& step, LaneFrame& frame);

    // The number of steps from `at` that store one vector a component each, or
    // zero.
    int countRecordStores(int at, int end) const;
    bool isComponentStore(const Plan::Step& first, int at, int component) const;
    void findMergedStores();
    void emitRecordStore(int at, int count, LaneFrame& frame);
    void emitDeclare(const Plan::Step& step, const LaneFrame& frame);
    void emitAssign(const Plan::Step& step, LaneFrame& frame);

    void emitBranch(const Plan::Step& step, LaneFrame& frame);
    void emitUniformBranch(const Plan::Step& step, LaneFrame& frame);
    void emitLaneBranch(int block,
                        std::string_view wanted,
                        const std::string& lanes,
                        LaneFrame& frame);

    void emitLoop(const Plan::Step& step, LaneFrame& frame);
    void repeatCondition(const Plan::Step& step, LaneFrame& looping);
    void emitBreakIf(const Plan::Step& step, LaneFrame& frame);
    bool emitJump(StatementKind jump, LaneFrame& frame, bool frameOutlivesBlock);
    void removeFromEnclosing(StatementKind jump, LaneFrame& frame);
    void removeLanes(const std::string& mask, const std::string& leaving);
    void skipWhenEmptied(LaneFrame& frame);

    bool isEmptyBlock(int block) const;
    bool assignsLocal(int block, int slot) const;
    bool continuesLoop(int block) const;
    bool isSameInEveryLane(int id) const;
    bool isConstantTrue(int id) const;
    bool isLocalRead(int slot) const;
    bool isUsedOnlyByMergedStores(int id) const;

    std::string maskOf(const LaneFrame& frame);
    std::string narrow(const LaneFrame& frame, int condition);
    const std::string& localName(int slot);

    NativeSourceBlock& lines()
    {
        return isConstructing ? constructorLines : runLines;
    }

    void emitNode(int id);
    void emitRead(int id);
    void emitAtomicLoad(int id);
    void emitVectorRead(int id);
    void emitConstruct(int id);
    void emitSwizzle(int id);

    // Any other node: one operation on scalars for each component of its value,
    // in which a scalar argument is the same for them all.
    void emitComponentwise(int id);
    NativeExpression makeVector(int id,
                                std::string_view operation,
                                const Vector<NativeExpression>& components);

    // The variable that has `value`, a part of node `id`'s own.
    std::string
        declarePart(int id, std::string_view wanted, const NativeExpression& value);

    // Those that can be empty are where there is no C++ for the operation.
    std::optional<Operation> describeOperation(int id, int component);
    std::optional<Operation> describeSpelled(int id, int component);
    std::optional<Operation>
        describeMath(int id, int component, MathFunction function);
    std::optional<Operation> describeHelper(int id, int component);
    std::optional<Operation> describeCopyBits(int id, int component);
    Operation describeShift(int id, int component);
    Operation describeUniformDivision(int id, int component);
    Operation describeComparison(int id);
    std::optional<Operation> describeSelect(int id, int component);
    Operation describeFromMask(int id);
    Operation describeMix(int id, int component);

    // What the components share is declared for the first and found by the rest.
    Operation describeGeometric(int id, int component);
    std::string declareShared(int id,
                              std::string_view wanted,
                              const NativeExpression& value);
    std::string declareSquaredLength(int id);

    // Over the components of the node's vectors, added in order.
    NativeExpression makeDot(int id, int left, int right);
    NativeExpression makeSquaredDistance(int id);
    template <typename MakeTerm>
    NativeExpression makeSum(int id, const MakeTerm& makeTerm);

    void define(int id, std::string_view operation, const NativeExpression& value);

    // False when a known value serves instead.
    bool defineAs(int id, std::string_view wanted, const NativeExpression& value);

    bool isRepeatable(int id) const;

    // A value in a member serves where a variable is asked for.
    const KnownValue*
        findKnown(int id, const NativeExpression& value, Holder holder) const;
    void remember(int id,
                  const std::string& variable,
                  const NativeExpression& value,
                  Holder holder);
    void forgetValuesOf(const std::string& variable);
    void forgetValuesAssignedIn(const Plan::Step& loop);
    void enterScope() { ++scope; }
    void leaveScope();

    int argumentOf(int id, int which) const
    {
        return plan.argument(plan.node(id), which);
    }
    ValueType argumentType(int id, int which) const
    {
        return graph.expr(argumentOf(id, which)).type;
    }
    bool isThreadId(int id) const
    {
        return graph.expr(id).kind == ExprKind::ThreadId;
    }

    std::string valueOf(int id);
    std::string valueAs(int id, ValueType type);
    std::string convert(const std::string& value, ValueType given, ValueType type);
    std::string readingMask();

    // The component is ignored for a scalar.
    std::string componentOf(int id, int component);
    std::string argumentAs(int id, int which, ValueType type, int component = 0);
    NativeExpression
        makeInfix(int id, ValueType type, std::string_view operation, int component);
    std::string uniformValue(int slot);
    std::string uniformDivisorOf(int id);
    std::string constantValue(ValueType type, Word word);
    const std::string& buffer(int slot);

    std::string structName() const
    {
        return Strings::capitalize(name.function) + "Kernel";
    }
    Vector<Member> describeMembers() const;
    NativeSourceBlock describeStruct() const;
    NativeSourceBlock describeRun() const;
    NativeSourceBlock describeFunction() const;
    std::string exportName() const;
    NativeSourceBlock describeExport() const;
    NativeSourceBlock assemble(const std::optional<KernelExport>& exported) const;

    const ShaderGraph& graph;
    const Plan& plan;
    NativeKernelName name;
    std::optional<KernelExport> kernelExport;
    RunLength runLength;
    NativeBlockNames blockNames;

    // Of a kernel in blocks, in place of lines.
    Vector<NativeStatement> statements;

    std::string reason;
    NativeNames names;
    int operationCount = 0;
    bool usesThreadLanes = false;
    bool usesActiveMask = false;
    bool hasStore = false;
    bool isConstructing = false;
    const LaneFrame* readingFrame = nullptr;

    Vector<Resource> buffers;
    Vector<Resource> uniforms;
    Vector<NamedConstant> constants;
    Vector<NamedDivisor> divisors;
    Vector<Local> locals;
    Vector<KnownValue> knownValues;
    int scope = 0;

    // Those besides the buffers.
    Vector<Member> members;

    // The ids of the steps whose component an earlier step's store writes.
    Vector<int> mergedStores;

    // The indices of those stores alone, by node id, which need no variable.
    Vector<int> unusedIndices;

    // The name a node's value has at this point of the kernel, by node id.
    Vector<std::string> values;

    NativeSourceBlock constructorLines {constructorIndent};
    NativeSourceBlock runLines {runIndent};
};

NativeKernelSource NativeKernelEmitter::emit()
{
    checkDispatch();

    if (isRefused())
        return {{}, reason};

    nameResources();
    findMergedStores();

    if (isInBlocks())
        nameBlock();

    emitConstructor();
    emitRun();

    if (!hasStore)
        refuse("a kernel that stores nothing");

    if (isInBlocks() && !isRefused())
        arrangeBlock();

    if (isRefused())
        return {{}, reason};

    auto kernelAlone = assemble({});

    if (!kernelAlone.fitsColumns())
    {
        refuse("names this long or blocks this deep");
        return {{}, reason};
    }

    if (kernelExport)
        return {assemble(kernelExport).text(), {}};

    return {kernelAlone.text(), {}};
}

void NativeKernelEmitter::emitConstructor()
{
    const auto& work = plan.dispatchSchedule();
    isConstructing = true;

    for (auto at = work.begin; at < work.end && !isRefused(); ++at)
        emitNode(plan.schedule()[at]);

    knownValues.clear();
    isConstructing = false;
}

void NativeKernelEmitter::emitRun()
{
    auto root = LaneFrame {"active"};
    root.isWhole = true;
    root.exit = "return";
    emitBlock(plan.rootBlock(), root, false);
}

void NativeKernelEmitter::nameBlock()
{
    blockNames = {names.claim("lane"),
                  names.claim("activeThreads"),
                  names.claim("count"),
                  names.claim("blockLength")};
    runLines = NativeSourceBlock {runLines.innerIndentation()};
}

void NativeKernelEmitter::arrangeBlock()
{
    auto all = Vector<NativeStatement> {};

    for (const auto& constant: constants)
        if (constant.usedByRun)
            all.add({constant.name,
                     describeType(constant.type),
                     makeText(getConstantText(constant.type, constant.word))});

    if (usesActiveMask)
        all.add({"active",
                 describeType(ValueType::Bool),
                 makeText(Strings::format("leadingLanes({})", activeLanesText()))});

    if (usesThreadLanes)
        all.add({"threadLanes",
                 describeType(ValueType::UInt),
                 makeText(Strings::format("U32::laneIndices({})", threadText()))});

    for (const auto& statement: statements)
        all.add(statement);

    if (auto body = describeBlocks(all, blockNames, names, runIndent))
        runLines = *body;
    else
        refuse("this many values in blocks");
}

std::string NativeKernelEmitter::threadText() const
{
    return isInBlocks() ? "thread + " + blockNames.lane : "thread";
}

std::string NativeKernelEmitter::activeLanesText() const
{
    return isInBlocks() ? Strings::format("lesser({} - {}, laneCount)",
                                          blockNames.activeThreads,
                                          blockNames.lane)
                        : "activeLanes";
}

std::string NativeKernelEmitter::runParameters() const
{
    return Strings::format("Word thread, Word {}",
                           isInBlocks() ? blockNames.activeThreads : "activeLanes");
}

void NativeKernelEmitter::declareValue(const std::string& variable,
                                       ValueType type,
                                       const NativeExpression& value)
{
    if (isInBlocks() && !isConstructing)
        statements.add({variable, describeType(type), value});
    else
        lines().declare(variable, value);
}

void NativeKernelEmitter::addStore(const NativeExpression& store)
{
    if (isInBlocks())
        statements.add({{}, {}, store});
    else
        lines().addStatement(store);
}

void NativeKernelEmitter::refuse(std::string_view construct)
{
    if (!isRefused())
        reason = Strings::format("the native kernel generator does not support {}",
                                 construct);
}

void NativeKernelEmitter::checkDispatch()
{
    auto shape = plan.groupShape();

    if (!plan.isValid())
        reason = plan.reason();
    else if (plan.rank() != DispatchRank::OneD || shape.y != 1 || shape.z != 1)
        refuse("a dispatch of more than one dimension");
    else if (!plan.guardsBounds())
        refuse("a barrier");
    else if (plan.groupSchedule().begin < plan.groupSchedule().end)
        refuse("a value computed from the group id");
}

void NativeKernelEmitter::nameResources()
{
    values.resize(graph.nodeCount());

    auto nameOr = [&](const std::string& given, std::string_view kind, int slot)
    { return names.claim(given.empty() ? Strings::concat(kind, slot) : given); };

    for (auto slot = 0; slot < plan.storageSlotCount(); ++slot)
        buffers.add({nameOr(graph.storageBufferName(slot), "buffer", slot)});

    for (auto slot = 0; slot < plan.uniformCount(); ++slot)
        uniforms.add({nameOr(graph.uniformName(slot), "uniform", slot)});

    locals.resize(graph.variables().size());
}

bool NativeKernelEmitter::emitBlock(int block,
                                    LaneFrame& frame,
                                    bool frameOutlivesBlock)
{
    const auto* enclosing = readingFrame;
    readingFrame = &frame;

    auto wereInScope = EA::Vectors::transform(
        locals, [](const Local& local) { return local.frame; });
    enterScope();
    auto jumpsPast = emitSteps(block, frame, frameOutlivesBlock);
    leaveScope();

    for (auto slot = 0; slot < locals.size(); ++slot)
        locals[slot].frame = wereInScope[slot];

    readingFrame = enclosing;
    return jumpsPast;
}

bool NativeKernelEmitter::emitSteps(int block,
                                    LaneFrame& frame,
                                    bool frameOutlivesBlock)
{
    const auto& range = plan.block(block);
    auto openBraces = 0;
    auto jumpsPast = false;

    for (auto at = range.begin; at < range.end && !isRefused(); ++at)
    {
        const auto& step = plan.step(plan.blockStep(at));

        if (at > range.begin && step.kind != plan.step(plan.blockStep(at - 1)).kind)
            lines().separate();

        if (step.kind == StatementKind::Break || step.kind == StatementKind::Continue
            || step.kind == StatementKind::Return)
        {
            jumpsPast = emitJump(step.kind, frame, frameOutlivesBlock);
            break;
        }

        if (auto stores = countRecordStores(at, range.end); stores > 0)
        {
            emitRecordStore(at, stores, frame);
            at += stores - 1;
            continue;
        }

        emitStep(step, frame);

        if (frame.hasShrunk && at + 1 < range.end)
        {
            openBraces += frame.exit.empty() ? 1 : 0;
            skipWhenEmptied(frame);
        }
    }

    for (; openBraces > 0; --openBraces)
    {
        lines().closeBrace();
        jumpsPast = false;
    }

    return jumpsPast;
}

void NativeKernelEmitter::skipWhenEmptied(LaneFrame& frame)
{
    frame.hasShrunk = false;
    lines().separate();

    if (frame.exit.empty())
    {
        lines().add(Strings::format("if ({}.any())", frame.mask));
        lines().openBrace();
        return;
    }

    lines().addGuarded(Strings::format("!{}.any()", frame.mask), frame.exit + ";");
    lines().separate();
}

void NativeKernelEmitter::emitStep(const Plan::Step& step, LaneFrame& frame)
{
    switch (step.kind)
    {
        case StatementKind::Declare:
            emitDeclare(step, frame);
            return;
        case StatementKind::Assign:
            emitAssign(step, frame);
            return;
        case StatementKind::Store:
            emitStore(step, frame);
            return;
        case StatementKind::VectorStore:
            emitSchedule(step);
            emitVectorStore(step, step.value, frame);
            return;
        case StatementKind::Atomic:
            emitAtomic(step, frame);
            return;
        case StatementKind::If:
            emitBranch(step, frame);
            return;
        case StatementKind::Loop:
            emitLoop(step, frame);
            return;
        case StatementKind::BreakIf:
            emitBreakIf(step, frame);
            return;
        default:
            refuse(describeStatement(step.kind));
            return;
    }
}

// True when it added any lines.
bool NativeKernelEmitter::emitSchedule(const Plan::Step& step)
{
    if (step.scheduleBegin == step.scheduleEnd)
        return false;

    auto before = lines().size();
    lines().separate();

    for (auto at = step.scheduleBegin; at < step.scheduleEnd && !isRefused(); ++at)
        emitNode(plan.schedule()[at]);

    return lines().size() > before;
}

void NativeKernelEmitter::emitDeclare(const Plan::Step& step, const LaneFrame& frame)
{
    auto type = graph.variables()[step.slot];

    if (graph.variableArraySize(step.slot) > 0)
        refuse("a private array");
    else if (graph.variableStructType(step.slot) >= 0)
        refuse("a struct variable");
    else if (!isLaneType(type) && !isLaneVector(type))
        refuse(Strings::format("a local variable of type {}", typeName(type)));

    if (isRefused())
        return;

    emitSchedule(step);
    auto value = valueOf(step.value);
    auto& local = locals[step.slot];
    local.name = names.claim("variable");
    local.frame = &frame;
    declareValue(local.name, type, makeText(value));
}

// A lane outside the frame the variable was declared in never reads it again, so
// an assignment by the whole of that frame needs no mask. In a block, where a
// variable is declared again in each loop, it makes a new variable.
void NativeKernelEmitter::emitAssign(const Plan::Step& step, LaneFrame& frame)
{
    const auto& variable = localName(step.slot);

    if (isRefused())
        return;

    emitSchedule(step);
    auto value = valueOf(step.value);

    if (isInBlocks())
    {
        locals[step.slot].name = names.claim("variable");
        declareValue(variable, graph.variables()[step.slot], makeText(value));
        return;
    }

    if (locals[step.slot].frame == &frame)
        lines().assign(variable, makeText(value));
    else
        lines().addStatement({"assign", {variable, value, maskOf(frame)}});

    forgetValuesOf(variable);
}

void NativeKernelEmitter::emitBranch(const Plan::Step& step, LaneFrame& frame)
{
    emitSchedule(step);

    auto hasElse = step.elseBody >= 0 && !isEmptyBlock(step.elseBody);

    if (isRefused() || (isEmptyBlock(step.body) && !hasElse))
        return;

    if (isSameInEveryLane(step.value))
    {
        emitUniformBranch(step, frame);
        return;
    }

    const auto& expr = graph.expr(step.value);
    auto condition = valueOf(step.value);
    auto isReassigned = hasElse && expr.kind == ExprKind::VarRead
                        && assignsLocal(step.body, expr.index);

    if (isReassigned)
    {
        auto copy = names.claim("condition");
        lines().declare(copy, makeText(condition));
        condition = copy;
    }

    auto lanes = maskOf(frame);

    if (!isEmptyBlock(step.body))
        emitLaneBranch(
            step.body, "taken", Strings::format("{} & {}", lanes, condition), frame);

    if (hasElse)
        emitLaneBranch(step.elseBody,
                       "notTaken",
                       Strings::format("{}.andNot({})", lanes, condition),
                       frame);
}

void NativeKernelEmitter::emitUniformBranch(const Plan::Step& step, LaneFrame& frame)
{
    auto hasThen = !isEmptyBlock(step.body);
    auto hasElse = step.elseBody >= 0 && !isEmptyBlock(step.elseBody);

    lines().separate();
    lines().add(
        Strings::format("if ({}{}.any())", hasThen ? "" : "!", valueOf(step.value)));
    lines().openBrace();
    emitBlock(hasThen ? step.body : step.elseBody, frame, true);
    lines().closeBrace();

    if (hasThen && hasElse)
    {
        lines().addElse();
        lines().openBrace();
        emitBlock(step.elseBody, frame, true);
        lines().closeBrace();
    }
}

void NativeKernelEmitter::emitLaneBranch(int block,
                                         std::string_view wanted,
                                         const std::string& lanes,
                                         LaneFrame& frame)
{
    auto branch = LaneFrame {names.claim(wanted), &frame};

    lines().separate();
    lines().addMaskBranch(branch.mask, lanes);
    lines().openBrace();
    emitBlock(block, branch, false);
    lines().closeBrace();
}

// The condition is computed before the loop and again at the end of each pass,
// where what only depends on immutable values keeps its first result.
void NativeKernelEmitter::emitLoop(const Plan::Step& step, LaneFrame& frame)
{
    emitSchedule(step);

    if (isRefused())
        return;

    auto looping = names.claim("looping");
    auto body = LaneFrame {looping, &frame};
    body.isLoop = true;
    auto isSplit = continuesLoop(step.body);

    lines().declare(looping, makeText(narrow(frame, step.value)));
    lines().separate();
    lines().add(Strings::format("while ({}.any())", looping));
    lines().openBrace();
    forgetValuesAssignedIn(step);

    if (isSplit)
    {
        body.mask = names.claim("iterating");
        body.looping = looping;
        lines().declare(body.mask, makeText(looping));
        lines().separate();
    }
    else
    {
        body.exit = "break";
    }

    if (!emitBlock(step.body, body, !isSplit))
    {
        auto remaining = LaneFrame {looping, &frame};
        remaining.isLoop = true;
        remaining.exit = "break";

        if (step.continuing >= 0)
            emitBlock(step.continuing, remaining, true);

        repeatCondition(step, remaining);
    }

    lines().closeBrace();
}

void NativeKernelEmitter::repeatCondition(const Plan::Step& step, LaneFrame& looping)
{
    if (graph.isPure(step.value))
        return;

    const auto* enclosing = readingFrame;
    readingFrame = &looping;
    enterScope();
    lines().separate();

    for (auto at = step.scheduleBegin; at < step.scheduleEnd && !isRefused(); ++at)
        if (auto id = plan.schedule()[at]; !graph.isPure(id))
            emitNode(id);

    lines().assign(looping.mask, makeText(narrow(looping, step.value)));
    leaveScope();
    readingFrame = enclosing;
}

// The statement ends its loop's continuing block, whose lanes are all those
// still looping.
void NativeKernelEmitter::emitBreakIf(const Plan::Step& step, LaneFrame& frame)
{
    emitSchedule(step);
    removeLanes(frame.mask, valueOf(step.value));
}

bool NativeKernelEmitter::emitJump(StatementKind jump,
                                   LaneFrame& frame,
                                   bool frameOutlivesBlock)
{
    lines().separate();
    removeFromEnclosing(jump, frame);

    if (!frameOutlivesBlock)
        return false;

    if (!frame.exit.empty())
    {
        lines().add(frame.exit + ";");
        return true;
    }

    lines().assign(frame.mask, makeText(constantValue(ValueType::Bool, 0)));
    frame.hasShrunk = true;
    return false;
}

// Takes the frame's lanes out of every mask that must no longer have them, but
// for the frame's own.
void NativeKernelEmitter::removeFromEnclosing(StatementKind jump, LaneFrame& frame)
{
    for (auto* from = &frame; from != nullptr; from = from->parent)
    {
        if (from != &frame)
        {
            removeLanes(maskOf(*from), frame.mask);
            from->isWhole = false;
            from->hasShrunk = true;
        }

        if (!from->looping.empty() && jump != StatementKind::Continue)
            removeLanes(from->looping, frame.mask);

        if (from->isLoop && jump != StatementKind::Return)
            return;
    }
}

void NativeKernelEmitter::removeLanes(const std::string& mask,
                                      const std::string& leaving)
{
    lines().assign(mask, makeText(Strings::format("{}.andNot({})", mask, leaving)));
}

bool NativeKernelEmitter::isEmptyBlock(int block) const
{
    const auto& range = plan.block(block);
    return range.begin == range.end;
}

bool NativeKernelEmitter::assignsLocal(int block, int slot) const
{
    if (block < 0)
        return false;

    const auto& range = plan.block(block);

    for (auto at = range.begin; at < range.end; ++at)
    {
        const auto& step = plan.step(plan.blockStep(at));

        if ((step.kind == StatementKind::Assign && step.slot == slot)
            || assignsLocal(step.body, slot) || assignsLocal(step.elseBody, slot)
            || assignsLocal(step.continuing, slot))
            return true;
    }

    return false;
}

// Whether a Continue in the loop's body, outside any loop nested in it, exists.
bool NativeKernelEmitter::continuesLoop(int block) const
{
    if (block < 0)
        return false;

    const auto& range = plan.block(block);

    for (auto at = range.begin; at < range.end; ++at)
    {
        const auto& step = plan.step(plan.blockStep(at));

        if (step.kind == StatementKind::Continue)
            return true;

        if (step.kind != StatementKind::Loop
            && (continuesLoop(step.body) || continuesLoop(step.elseBody)))
            return true;
    }

    return false;
}

bool NativeKernelEmitter::isSameInEveryLane(int id) const
{
    const auto& work = plan.dispatchSchedule();

    for (auto at = work.begin; at < work.end; ++at)
        if (plan.schedule()[at] == id)
            return true;

    return graph.expr(id).kind == ExprKind::Constant;
}

bool NativeKernelEmitter::isConstantTrue(int id) const
{
    const auto& expr = graph.expr(id);
    return expr.kind == ExprKind::Constant && expr.index != 0;
}

bool NativeKernelEmitter::isLocalRead(int slot) const
{
    for (auto id = 0; id < graph.nodeCount(); ++id)
        if (plan.node(id).used && graph.expr(id).kind == ExprKind::VarRead
            && graph.expr(id).index == slot)
            return true;

    return false;
}

bool NativeKernelEmitter::isUsedOnlyByMergedStores(int id) const
{
    for (auto user = 0; user < graph.nodeCount(); ++user)
        if (plan.node(user).used && graph.expr(user).args.contains(id))
            return false;

    for (auto which = 0; which < plan.stepCount(); ++which)
    {
        const auto& other = plan.step(which);

        if ((other.index == id || other.value == id || other.compare == id)
            && !mergedStores.contains(which))
            return false;
    }

    return true;
}

std::string NativeKernelEmitter::maskOf(const LaneFrame& frame)
{
    if (frame.parent == nullptr)
        usesActiveMask = true;

    return frame.mask;
}

std::string NativeKernelEmitter::narrow(const LaneFrame& frame, int condition)
{
    auto lanes = maskOf(frame);

    return isConstantTrue(condition)
               ? lanes
               : Strings::format("{} & {}", lanes, valueOf(condition));
}

const std::string& NativeKernelEmitter::localName(int slot)
{
    const auto& local = locals[slot];

    if (local.frame == nullptr)
        refuse("a local variable used outside the block that declares it");

    return local.name;
}

void NativeKernelEmitter::checkStore(const Plan::Step& step)
{
    auto type = graph.expr(step.value).type;

    if (plan.structStride(step.slot) != 0)
        refuse("a struct record");
    else if (!isWordType(plan.element(step.slot)))
        refuse(Strings::format("a store to a {} buffer",
                               typeName(plan.element(step.slot))));
    else if (!isWordType(type) && !isFloat32Vector(type))
        refuse(Strings::format("a stored {}", typeName(type)));
}

void NativeKernelEmitter::emitStore(const Plan::Step& step, LaneFrame& frame)
{
    checkStore(step);

    if (isRefused())
        return;

    if (emitSchedule(step))
        lines().separate();

    auto value = valueOf(step.value);
    auto output = buffer(step.slot);
    auto isAtomic = plan.access(step.slot) == BufferAccess::Atomic;
    hasStore = true;

    if (isAtomic || !isThreadId(step.index))
        addStore(
            {isAtomic ? "atomicStore" : "scatterActive",
             {output, valueAs(step.index, ValueType::UInt), value, maskOf(frame)}});
    else if (frame.isWhole)
        addStore({"storeLanes", {output, threadText(), value, activeLanesText()}});
    else
        lines().addStatement(
            {"storeActive", {output, "thread", value, maskOf(frame)}});
}

void NativeKernelEmitter::emitVectorStore(const Plan::Step& step,
                                          int vector,
                                          LaneFrame& frame)
{
    checkStore(step);

    if (isRefused())
        return;

    auto elements = valueAs(step.index, ValueType::UInt);
    auto value = valueOf(vector);
    hasStore = true;
    lines().separate();
    addStore({"scatterVector", {buffer(step.slot), elements, value, maskOf(frame)}});
}

int NativeKernelEmitter::countRecordStores(int at, int end) const
{
    const auto& first = plan.step(plan.blockStep(at));

    if (first.kind != StatementKind::Store || first.record < 0
        || !isFloat32Vector(graph.expr(first.record).type))
        return 0;

    auto count = componentCount(graph.expr(first.record).type);

    if (at + count > end)
        return 0;

    for (auto component = 0; component < count; ++component)
        if (!isComponentStore(first, at + component, component))
            return 0;

    return count;
}

bool NativeKernelEmitter::isComponentStore(const Plan::Step& first,
                                           int at,
                                           int component) const
{
    const auto& step = plan.step(plan.blockStep(at));

    if (step.kind != StatementKind::Store || step.slot != first.slot
        || step.record != first.record)
        return false;

    const auto& value = plan.node(step.value);

    if (value.op != Op::Swizzle || value.swizzle[0] != component
        || plan.argument(value, 0) != first.record)
        return false;

    if (component == 0)
        return true;

    if (plan.node(step.index).op != Op::AddI
        || argumentOf(step.index, 0) != first.index)
        return false;

    const auto& offset = graph.expr(argumentOf(step.index, 1));
    return offset.kind == ExprKind::Constant && offset.index == component;
}

void NativeKernelEmitter::findMergedStores()
{
    for (auto block = 0; block < plan.blockCount(); ++block)
    {
        const auto& range = plan.block(block);

        for (auto at = range.begin; at < range.end; ++at)
        {
            auto stores = countRecordStores(at, range.end);

            for (auto merged = 1; merged < stores; ++merged)
                mergedStores.add(plan.blockStep(at + merged));

            at += std::max(stores - 1, 0);
        }
    }

    for (auto which: mergedStores)
        if (auto index = plan.step(which).index; isUsedOnlyByMergedStores(index))
            unusedIndices.add(index);
}

// The steps after the first repeat its schedule's values that are not pure.
void NativeKernelEmitter::emitRecordStore(int at, int count, LaneFrame& frame)
{
    const auto& first = plan.step(plan.blockStep(at));
    emitSchedule(first);

    for (auto next = at + 1; next < at + count; ++next)
    {
        const auto& step = plan.step(plan.blockStep(next));

        for (auto i = step.scheduleBegin; i < step.scheduleEnd && !isRefused(); ++i)
        {
            if (auto id = plan.schedule()[i]; graph.isPure(id))
                emitNode(id);
        }
    }

    emitVectorStore(first, first.record, frame);
}

void NativeKernelEmitter::emitAtomic(const Plan::Step& step, LaneFrame& frame)
{
    const auto* spelling =
        findIn(atomicSpellings, step.atomic, &AtomicSpelling::operation);

    if (step.memory != MemorySpace::Buffer)
        refuse("threadgroup memory");
    else if (spelling == nullptr)
        refuse("an atomic minimum, maximum or compare-exchange");

    if (isRefused())
        return;

    if (emitSchedule(step))
        lines().separate();

    auto elements = valueAs(step.index, ValueType::UInt);
    auto operand = valueAs(step.value, step.type);
    auto target = buffer(step.buffer);
    auto operation = NativeExpression {std::string {spelling->text},
                                       {target, elements, operand, maskOf(frame)}};
    hasStore = true;

    if (!isLocalRead(step.slot))
    {
        lines().addStatement(operation);
        return;
    }

    auto& previous = locals[step.slot];
    previous.name = names.claim(target + "Before");
    previous.frame = &frame;
    lines().declare(previous.name, operation);
}

void NativeKernelEmitter::emitNode(int id)
{
    if (unusedIndices.contains(id))
        return;

    const auto& node = plan.node(id);
    const auto& expr = graph.expr(id);

    if (!isLaneType(expr.type) && !isLaneVector(expr.type))
    {
        refuse(Strings::format("a value of type {}", typeName(expr.type)));
        return;
    }

    switch (node.op)
    {
        case Op::Construct:
            emitConstruct(id);
            return;
        case Op::Swizzle:
            emitSwizzle(id);
            return;
        case Op::BufferRead:
            emitRead(id);
            return;
        case Op::BufferVectorRead:
            emitVectorRead(id);
            return;
        case Op::AtomicLoad:
            emitAtomicLoad(id);
            return;
        case Op::CopyBits:
            if (argumentType(id, 0) == expr.type)
            {
                values[id] = valueOf(argumentOf(id, 0));
                return;
            }

            break;
        default:
            break;
    }

    emitComponentwise(id);
}

void NativeKernelEmitter::emitComponentwise(int id)
{
    const auto& expr = graph.expr(id);
    auto wanted = std::string_view {};
    auto components = Vector<NativeExpression> {};

    for (auto component = 0; component < componentCount(expr.type); ++component)
    {
        auto operation = describeOperation(id, component);

        if (!operation)
        {
            refuse(describeExpression(expr));
            return;
        }

        wanted = operation->name;
        components.add(operation->value);
    }

    if (components.size() == 1)
        define(id, wanted, components[0]);
    else
        define(id, wanted, makeVector(id, wanted, components));
}

// Components too long for a line of their own are variables, as are a block's calls
// of array functions.
NativeExpression NativeKernelEmitter::makeVector(
    int id, std::string_view operation, const Vector<NativeExpression>& components)
{
    auto type = getVectorName(graph.expr(id).type);
    auto vector = NativeExpression {type, {}, true};

    for (const auto& component: components)
        vector.parts.add(component.flat());

    auto callsArrays =
        isInBlocks() && !isConstructing
        && std::ranges::any_of(components,
                               [](const NativeExpression& component)
                               { return isArrayFunction(component.callee); });

    if (!callsArrays && lines().canWrap(vector))
        return vector;

    auto ofVariables = NativeExpression {type, {}, true};

    for (auto which = 0; which < components.size(); ++which)
    {
        auto wanted = Strings::format("{}{}{}",
                                      operation,
                                      operationCount + 1,
                                      Strings::toUpperAscii(componentNames[which]));
        ofVariables.parts.add(declarePart(id, wanted, components[which]));
    }

    return ofVariables;
}

std::string NativeKernelEmitter::declarePart(int id,
                                             std::string_view wanted,
                                             const NativeExpression& value)
{
    if (const auto* known = findKnown(id, value, Holder::Variable))
        return known->name;

    auto part = names.claim(wanted);
    remember(id, part, value, Holder::Variable);
    declareValue(part, getElementType(graph.expr(id).type), value);
    return part;
}

std::optional<NativeKernelEmitter::Operation>
    NativeKernelEmitter::describeOperation(int id, int component)
{
    const auto& node = plan.node(id);

    switch (node.op)
    {
        case Op::UnaryMath:
            return describeMath(id, component, static_cast<MathFunction>(node.sub));
        case Op::Helper:
            return describeHelper(id, component);
        case Op::AbsS:
        {
            auto value = argumentAs(id, 0, ValueType::Int, component);
            return Operation {"magnitude", {"I32::max", {value, "-" + value}}};
        }
        case Op::CopyBits:
            return describeCopyBits(id, component);
        case Op::Shl:
        case Op::ShrU:
        case Op::ShrS:
            return describeShift(id, component);
        case Op::DivU:
        case Op::RemU:
            return describeUniformDivision(id, component);
        case Op::CmpF:
        case Op::CmpU:
        case Op::CmpS:
            return describeComparison(id);
        case Op::Select:
            return describeSelect(id, component);
        case Op::FloatFromMask:
        case Op::IntFromMask:
            return describeFromMask(id);
        case Op::Mix:
            return describeMix(id, component);
        case Op::Dot:
        case Op::Length:
        case Op::Distance:
        case Op::Normalize:
        case Op::Cross:
        case Op::Reflect:
        case Op::Refract:
        case Op::FaceForward:
            return describeGeometric(id, component);
        default:
            return describeSpelled(id, component);
    }
}

std::optional<NativeKernelEmitter::Operation>
    NativeKernelEmitter::describeSpelled(int id, int component)
{
    const auto& node = plan.node(id);
    const auto* spelling =
        findIn(operationSpellings, node.op, &OperationSpelling::op);
    auto type = getElementType(graph.expr(id).type);
    auto isBoolToggle = node.op == Op::Xor && type == ValueType::Bool;

    if (spelling == nullptr || isBoolToggle)
        return std::nullopt;

    auto value = NativeExpression {};

    switch (spelling->form)
    {
        case OperationForm::Infix:
            value = makeInfix(id, type, spelling->text, component);
            break;
        case OperationForm::Prefix:
            value = makeText(std::string {spelling->text}
                             + argumentAs(id, 0, type, component));
            break;
        case OperationForm::Member:
            value =
                makeText(Strings::format("{}.{}()",
                                         componentOf(argumentOf(id, 0), component),
                                         spelling->text));
            break;
        case OperationForm::Call:
            value.callee = spelling->text;

            for (auto which = 0; which < graph.expr(id).args.size(); ++which)
                value.parts.add(argumentAs(id, which, type, component));

            break;
    }

    return Operation {spelling->name, value};
}

std::optional<NativeKernelEmitter::Operation>
    NativeKernelEmitter::describeMath(int id, int component, MathFunction function)
{
    const auto* spelling = findIn(mathSpellings, function, &MathSpelling::function);

    if (spelling == nullptr)
        return std::nullopt;

    auto value = argumentAs(id, 0, ValueType::Float, component);
    return Operation {spelling->name, {std::string {spelling->text}, {value}}};
}

std::optional<NativeKernelEmitter::Operation>
    NativeKernelEmitter::describeHelper(int id, int component)
{
    auto helper = static_cast<HelperFunction>(plan.node(id).sub);

    if (helper != HelperFunction::SaturatingTanh)
        return std::nullopt;

    return describeMath(id, component, MathFunction::Tanh);
}

std::optional<NativeKernelEmitter::Operation>
    NativeKernelEmitter::describeCopyBits(int id, int component)
{
    auto target = getElementType(graph.expr(id).type);

    if (!isWordType(getElementType(argumentType(id, 0))) || !isWordType(target))
        return std::nullopt;

    auto value = componentOf(argumentOf(id, 0), component);

    if (target == ValueType::Float)
        return Operation {"bits", {"F32::fromBits", {value}}};

    auto conversion = target == ValueType::Int ? ".asSigned()" : ".asUnsigned()";
    return Operation {"bits", makeText(value + conversion)};
}

NativeKernelEmitter::Operation NativeKernelEmitter::describeShift(int id,
                                                                  int component)
{
    auto type = getElementType(graph.expr(id).type);
    auto operation = plan.node(id).op == Op::Shl ? "<<" : ">>";
    const auto& amount = graph.expr(argumentOf(id, 1));

    if (amount.kind != ExprKind::Constant)
        return {"shifted", makeInfix(id, type, operation, component)};

    auto shifted = argumentAs(id, 0, type, component);
    return {"shifted",
            {{}, {shifted, Strings::format("{} {}", operation, amount.index & 31)}}};
}

NativeKernelEmitter::Operation
    NativeKernelEmitter::describeUniformDivision(int id, int component)
{
    auto isRemainder = plan.node(id).op == Op::RemU;
    auto dividend = argumentAs(id, 0, ValueType::UInt, component);
    auto divisor = uniformDivisorOf(argumentOf(id, 1));

    return {isRemainder ? "remainder" : "quotient",
            {{}, {dividend, (isRemainder ? "% " : "/ ") + divisor}}};
}

NativeKernelEmitter::Operation NativeKernelEmitter::describeComparison(int id)
{
    auto relation = static_cast<Relation>(plan.node(id).sub);
    const auto* spelling =
        findIn(relationSpellings, relation, &RelationSpelling::relation);

    return {spelling->name, makeInfix(id, argumentType(id, 0), spelling->text, 0)};
}

std::optional<NativeKernelEmitter::Operation>
    NativeKernelEmitter::describeSelect(int id, int component)
{
    auto type = getElementType(graph.expr(id).type);

    if (type == ValueType::Bool)
    {
        refuse("a select between two Bools");
        return std::nullopt;
    }

    return Operation {"selected",
                      {"select",
                       {argumentAs(id, 0, ValueType::Bool),
                        argumentAs(id, 1, type, component),
                        argumentAs(id, 2, type, component)}}};
}

NativeKernelEmitter::Operation NativeKernelEmitter::describeFromMask(int id)
{
    auto type = graph.expr(id).type;
    auto one = type == ValueType::Float ? Lanes::toWord(1.0f) : Word {1};
    auto condition = argumentAs(id, 0, ValueType::Bool);
    auto whenTrue = constantValue(type, one);
    auto whenFalse = constantValue(type, 0);

    return {"converted", {"select", {condition, whenTrue, whenFalse}}};
}

NativeKernelEmitter::Operation NativeKernelEmitter::describeMix(int id,
                                                                int component)
{
    auto from = argumentAs(id, 0, ValueType::Float, component);
    auto to = argumentAs(id, 1, ValueType::Float, component);
    auto amount = argumentAs(id, 2, ValueType::Float, component);

    return {"mixed",
            {{},
             {from,
              Strings::format("+ ({}", to),
              Strings::format("- {})", from),
              Strings::format("* {}", amount)}}};
}

NativeKernelEmitter::Operation NativeKernelEmitter::describeGeometric(int id,
                                                                      int component)
{
    auto valueFrom = [&](int which, int from)
    { return argumentAs(id, which, ValueType::Float, from); };

    auto value = valueFrom(0, component);

    switch (plan.node(id).op)
    {
        case Op::Dot:
            return {"dot", makeDot(id, 0, 1)};

        case Op::Length:
            return {"length", {"F32::sqrt", {declareSquaredLength(id)}}};

        case Op::Distance:
        {
            auto squared =
                declareShared(id, "squaredDistance", makeSquaredDistance(id));
            return {"distance", {"F32::sqrt", {squared}}};
        }

        case Op::Normalize:
        {
            auto inverse = declareShared(
                id, "inverseLength", {"inverseSqrt", {declareSquaredLength(id)}});
            return {"normalized", {{}, {value, "* " + inverse}}};
        }

        case Op::Cross:
        {
            auto next = (component + 1) % 3;
            auto last = (component + 2) % 3;

            return {
                "cross",
                {{},
                 {Strings::format("{} * {}", valueFrom(0, next), valueFrom(1, last)),
                  Strings::format(
                      "- {} * {}", valueFrom(0, last), valueFrom(1, next))}}};
        }

        case Op::Reflect:
        {
            auto cosine = declareShared(id, "cosine", makeDot(id, 1, 0));
            return {"reflected",
                    {"reflect", {cosine, value, valueFrom(1, component)}}};
        }

        case Op::Refract:
        {
            auto cosine = declareShared(id, "cosine", makeDot(id, 1, 0));
            return {"refracted",
                    {"refract",
                     {cosine, value, valueFrom(1, component), valueFrom(2, 0)}}};
        }

        default:
        {
            auto cosine = declareShared(id, "cosine", makeDot(id, 2, 1));
            return {"facing", {"faceForward", {cosine, value}}};
        }
    }
}

std::string NativeKernelEmitter::declareShared(int id,
                                               std::string_view wanted,
                                               const NativeExpression& value)
{
    return declarePart(id, Strings::concat(wanted, operationCount + 1), value);
}

std::string NativeKernelEmitter::declareSquaredLength(int id)
{
    return declareShared(id, "squaredLength", makeDot(id, 0, 0));
}

NativeExpression NativeKernelEmitter::makeDot(int id, int left, int right)
{
    return makeSum(id,
                   [&](int component)
                   {
                       return Strings::format(
                           "{} * {}",
                           argumentAs(id, left, ValueType::Float, component),
                           argumentAs(id, right, ValueType::Float, component));
                   });
}

NativeExpression NativeKernelEmitter::makeSquaredDistance(int id)
{
    return makeSum(id,
                   [&](int component)
                   {
                       return Strings::format(
                           "squaredDifference({}, {})",
                           argumentAs(id, 0, ValueType::Float, component),
                           argumentAs(id, 1, ValueType::Float, component));
                   });
}

template <typename MakeTerm>
NativeExpression NativeKernelEmitter::makeSum(int id, const MakeTerm& makeTerm)
{
    auto sum = NativeExpression {{}, {makeTerm(0)}};

    for (auto component = 1; component < componentCount(argumentType(id, 0));
         ++component)
        sum.parts.add("+ " + makeTerm(component));

    return sum;
}

void NativeKernelEmitter::emitRead(int id)
{
    auto slot = plan.node(id).immediate;
    auto index = argumentOf(id, 0);
    auto isOwnElement = isThreadId(index);

    auto type = plan.element(slot);

    if (!isWordType(type))
    {
        refuse(Strings::format("a read of a {} buffer", typeName(type)));
        return;
    }

    auto source = buffer(slot);
    auto readsEveryLane = readingFrame == nullptr || readingFrame->isWhole;
    auto value = NativeExpression {};

    if (!readsEveryLane)
        value = {
            getReader("gatherActive", type),
            {source, argumentAs(id, 0, ValueType::UInt), maskOf(*readingFrame)}};
    else if (isOwnElement)
        value = {getReader("loadLanes", type), {source, threadText()}};
    else
        value = {getReader("gatherLanes", type),
                 {source, argumentAs(id, 0, ValueType::UInt)}};

    defineAs(id, source + "Value", value);
}

void NativeKernelEmitter::emitAtomicLoad(int id)
{
    auto source = buffer(plan.node(id).immediate);

    defineAs(id,
             source + "Value",
             {getReader("atomicLoad", graph.expr(id).type, ValueType::UInt),
              {source, argumentAs(id, 0, ValueType::UInt), readingMask()}});
}

void NativeKernelEmitter::emitVectorRead(int id)
{
    auto slot = plan.node(id).immediate;

    if (plan.element(slot) != ValueType::Float)
    {
        refuse(Strings::format("a vector read of a {} buffer",
                               typeName(plan.element(slot))));
        return;
    }

    auto source = buffer(slot);

    defineAs(id,
             source + "Value",
             {std::string {getVectorReader(graph.expr(id).type)},
              {source, argumentAs(id, 0, ValueType::UInt), readingMask()}});
}

void NativeKernelEmitter::emitConstruct(int id)
{
    auto type = graph.expr(id).type;
    auto components = Vector<std::string> {};

    for (auto which = 0; which < plan.node(id).argCount; ++which)
        for (auto component = 0; component < componentCount(argumentType(id, which));
             ++component)
            components.add(argumentAs(id, which, getElementType(type), component));

    define(id, "vector", {getVectorName(type), components, true});
}

void NativeKernelEmitter::emitSwizzle(int id)
{
    const auto& node = plan.node(id);
    auto source = argumentType(id, 0);

    if (!isLaneVector(source))
    {
        refuse(Strings::format("a component of a {}", typeName(source)));
        return;
    }

    auto components = Vector<std::string> {};

    for (auto which = 0; which < node.components; ++which)
        components.add(componentOf(argumentOf(id, 0),
                                   node.swizzle[static_cast<std::size_t>(which)]));

    if (node.components == 1)
        values[id] = components[0];
    else
        define(
            id, "swizzled", {getVectorName(graph.expr(id).type), components, true});
}

void NativeKernelEmitter::define(int id,
                                 std::string_view operation,
                                 const NativeExpression& value)
{
    if (defineAs(id, Strings::concat(operation, operationCount + 1), value))
        ++operationCount;
}

bool NativeKernelEmitter::defineAs(int id,
                                   std::string_view wanted,
                                   const NativeExpression& value)
{
    auto holder = isConstructing ? Holder::Member : Holder::Variable;

    if (const auto* known = findKnown(id, value, holder))
    {
        values[id] = known->name;
        return false;
    }

    const auto* part = findKnown(id, value, Holder::Variable);
    auto definition = part != nullptr ? makeText(part->name) : value;

    values[id] = names.claim(wanted);
    remember(id, values[id], value, holder);

    if (!isConstructing)
    {
        declareValue(values[id], graph.expr(id).type, definition);
        return true;
    }

    members.add({getVectorName(graph.expr(id).type), values[id], {}});
    lines().assign(values[id], definition);
    return true;
}

// Whether computing it again gives the same value, but for assigned variables.
bool NativeKernelEmitter::isRepeatable(int id) const
{
    const auto& node = plan.node(id);
    auto readsBuffer = node.op == Op::BufferRead || node.op == Op::BufferVectorRead;

    return node.op != Op::AtomicLoad
           && (!readsBuffer || plan.access(node.immediate) == BufferAccess::Read);
}

const NativeKernelEmitter::KnownValue* NativeKernelEmitter::findKnown(
    int id, const NativeExpression& value, Holder holder) const
{
    if (!isRepeatable(id))
        return nullptr;

    auto text = value.flat();

    for (const auto& known: knownValues)
        if ((holder == Holder::Variable || known.holder == Holder::Member)
            && known.expression.flat() == text)
            return &known;

    return nullptr;
}

void NativeKernelEmitter::remember(int id,
                                   const std::string& variable,
                                   const NativeExpression& value,
                                   Holder holder)
{
    if (isRepeatable(id))
        knownValues.add({value, variable, scope, holder});
}

void NativeKernelEmitter::forgetValuesOf(const std::string& variable)
{
    knownValues.eraseIf([&](const KnownValue& known)
                        { return known.expression.names(variable); });
}

// The body's next pass finds the variables it assigns changed.
void NativeKernelEmitter::forgetValuesAssignedIn(const Plan::Step& loop)
{
    for (auto slot = 0; slot < locals.size(); ++slot)
        if (locals[slot].frame != nullptr
            && (assignsLocal(loop.body, slot)
                || assignsLocal(loop.continuing, slot)))
            forgetValuesOf(locals[slot].name);
}

void NativeKernelEmitter::leaveScope()
{
    --scope;
    knownValues.eraseIf([&](const KnownValue& known)
                        { return known.scope > scope; });
}

std::string NativeKernelEmitter::valueOf(int id)
{
    const auto& expr = graph.expr(id);

    if (plan.node(id).op != Op::Leaf)
        return values[id];

    auto isVectorLocal = isLaneVector(expr.type) && expr.kind == ExprKind::VarRead;

    if ((!isLaneType(expr.type) && !isVectorLocal)
        || (expr.type == ValueType::Bool && expr.kind == ExprKind::Uniform))
    {
        refuse(Strings::format("a value of type {}", typeName(expr.type)));
        return {};
    }

    switch (expr.kind)
    {
        case ExprKind::Constant:
            return constantValue(expr.type, getConstantWord(expr));
        case ExprKind::VarRead:
            return localName(expr.index);
        case ExprKind::Uniform:
            return uniformValue(expr.index);
        case ExprKind::ThreadId:
            usesThreadLanes = true;
            return "threadLanes";
        default:
            refuse(describeExpression(expr));
            return {};
    }
}

NativeExpression NativeKernelEmitter::makeInfix(int id,
                                                ValueType type,
                                                std::string_view operation,
                                                int component)
{
    auto left = argumentAs(id, 0, type, component);
    auto right = argumentAs(id, 1, type, component);
    return {{}, {left, Strings::format("{} {}", operation, right)}};
}

std::string NativeKernelEmitter::readingMask()
{
    return readingFrame != nullptr ? maskOf(*readingFrame)
                                   : constantValue(ValueType::Bool, 1);
}

std::string NativeKernelEmitter::componentOf(int id, int component)
{
    if (!isLaneVector(graph.expr(id).type))
        return valueOf(id);

    return Strings::format("{}.{}", valueOf(id), componentNames[component]);
}

std::string
    NativeKernelEmitter::argumentAs(int id, int which, ValueType type, int component)
{
    auto argument = argumentOf(id, which);
    auto given = graph.expr(argument).type;

    if (!isLaneVector(given))
        return valueAs(argument, type);

    return convert(componentOf(argument, component), getElementType(given), type);
}

std::string NativeKernelEmitter::valueAs(int id, ValueType type)
{
    return convert(valueOf(id), graph.expr(id).type, type);
}

std::string NativeKernelEmitter::convert(const std::string& value,
                                         ValueType given,
                                         ValueType type)
{
    if (given == type)
        return value;

    if (given == ValueType::Int && type == ValueType::UInt)
        return value + ".asUnsigned()";

    if (given == ValueType::UInt && type == ValueType::Int)
        return value + ".asSigned()";

    refuse(Strings::format("a {} used as a {}", typeName(given), typeName(type)));
    return {};
}

std::string NativeKernelEmitter::uniformValue(int slot)
{
    auto& uniform = uniforms[slot];

    if (!uniform.used)
    {
        auto type = plan.uniformType(slot);
        auto reader = std::string_view {"uniformUInt"};

        if (type == ValueType::Float)
            reader = "uniformFloat";
        else if (type == ValueType::Int)
            reader = "uniformInt";

        members.add(
            {getVectorName(type),
             uniform.name,
             Strings::format("{}(dispatch, {})", reader, plan.uniformOffset(slot))});
        uniform.used = true;
    }

    return uniform.name;
}

std::string NativeKernelEmitter::uniformDivisorOf(int id)
{
    const auto& expr = graph.expr(id);
    auto isUniform = expr.kind == ExprKind::Uniform;

    if ((!isUniform && expr.kind != ExprKind::Constant) || !isWordType(expr.type))
    {
        refuse("an integer division by anything but a uniform or a constant");
        return {};
    }

    for (const auto& divisor: divisors)
        if (divisor.kind == expr.kind && divisor.index == expr.index)
            return divisor.name;

    auto base =
        isUniform ? uniforms[expr.index].name
                  : getConstantName(ValueType::UInt, static_cast<Word>(expr.index));
    auto divisor = names.claim(base + "Divisor");
    divisors.add({expr.kind, expr.index, divisor});

    auto initializer = isUniform ? Strings::format("uniformDivisor(dispatch, {})",
                                                   plan.uniformOffset(expr.index))
                                 : Strings::format("{}u", getConstantWord(expr));
    members.add({"UniformDivisor", divisor, initializer});
    return divisor;
}

std::string NativeKernelEmitter::constantValue(ValueType type, Word word)
{
    auto found = std::ranges::find_if(
        constants,
        [&](const NamedConstant& constant)
        { return constant.type == type && constant.word == word; });

    if (found == constants.end())
    {
        auto wanted = getConstantName(type, word);

        if (names.isTaken(wanted) && wanted != unnamedConstant)
            wanted += getTypeSuffix(type);

        constants.add({type, word, names.claim(wanted)});
        found = constants.end() - 1;
    }

    (isConstructing ? found->usedByConstructor : found->usedByRun) = true;
    return found->name;
}

const std::string& NativeKernelEmitter::buffer(int slot)
{
    buffers[slot].used = true;
    return buffers[slot].name;
}

Vector<NativeKernelEmitter::Member> NativeKernelEmitter::describeMembers() const
{
    auto described = Vector<Member> {};

    for (auto slot = 0; slot < buffers.size(); ++slot)
        if (buffers[slot].used)
            described.add({"NativeSlot",
                           buffers[slot].name,
                           Strings::format("dispatch.slots[{}]", slot)});

    for (const auto& member: members)
        described.add(member);

    return described;
}

NativeSourceBlock NativeKernelEmitter::describeStruct() const
{
    auto text = NativeSourceBlock {0};
    auto initializers = NativeSourceBlock {constructorIndent};
    auto constructor = NativeSourceBlock {constructorIndent};
    auto declarations = NativeSourceBlock {memberIndent};

    for (const auto& member: describeMembers())
    {
        declarations.add(Strings::format("{} {};", member.type, member.name));

        if (!member.initializer.empty())
            initializers.add(Strings::format("{} {}({})",
                                             initializers.isEmpty() ? ":" : ",",
                                             member.name,
                                             member.initializer));
    }

    for (const auto& constant: constants)
        if (constant.usedByConstructor)
            constructor.declare(
                constant.name,
                makeText(getConstantText(constant.type, constant.word)));

    constructor.separate();
    constructor.append(constructorLines);

    text.add(Strings::format("struct {}", structName()));
    text.openBrace();
    text.add(Strings::format("explicit {}(const NativeDispatch& dispatch)",
                             structName()));
    text.append(initializers);
    text.openBrace();
    text.append(constructor);
    text.closeBrace();
    text.separate();
    text.add(Strings::format("void run({}) const;", runParameters()));
    text.separate();
    text.append(declarations);
    text.closeBrace(";");

    return text;
}

NativeSourceBlock NativeKernelEmitter::describeRun() const
{
    auto text = NativeSourceBlock {0};
    text.add(
        Strings::format("void {}::run({}) const", structName(), runParameters()));
    text.openBrace();

    if (isInBlocks())
    {
        text.append(runLines);
        text.closeBrace();
        return text;
    }

    for (const auto& constant: constants)
        if (constant.usedByRun)
            text.declare(constant.name,
                         makeText(getConstantText(constant.type, constant.word)));

    text.separate();

    if (usesActiveMask)
        text.add("auto active = leadingLanes(activeLanes);");

    if (usesThreadLanes)
        text.add("auto threadLanes = U32::laneIndices(thread);");

    text.separate();
    text.append(runLines);
    text.closeBrace();

    return text;
}

NativeSourceBlock NativeKernelEmitter::describeFunction() const
{
    auto text = NativeSourceBlock {0};
    text.add(Strings::format(
        "void {}(const NativeDispatch& dispatch, NativeGroupRange groups)",
        name.function));
    text.openBrace();
    text.add(Strings::format("constexpr auto groupWidth = Word {{{}}};",
                             plan.groupShape().x));
    text.separate();
    text.add(Strings::format("auto kernel = {} {{dispatch}};", structName()));
    text.separate();
    text.add("while (groups.begin < groups.end)");
    text.openBrace();
    text.add("auto threads = takeThreadRow(groups, dispatch, groupWidth);");
    text.separate();

    if (isInBlocks())
    {
        text.add(
            Strings::format("forEachBlock<{}>(threads.begin,", nativeBlockLength));
        text.add("                  threads.end,");
        text.add("                  [&](Word thread, Word activeThreads)");
        text.add("                  { kernel.run(thread, activeThreads); });");
    }
    else
    {
        text.add("forEachRegister(threads.begin,");
        text.add("                threads.end,");
        text.add("                [&](Word thread, Word activeLanes)");
        text.add("                { kernel.run(thread, activeLanes); });");
    }

    text.closeBrace();
    text.closeBrace();

    return text;
}

std::string NativeKernelEmitter::exportName() const
{
    return Strings::capitalize(name.function) + "Export";
}

NativeSourceBlock NativeKernelEmitter::describeExport() const
{
    auto exportType =
        Strings::format("{}::{}", name.enclosingNamespace, exportName());

    auto function = NativeSourceBlock {0};
    function.add(exportType);
    function.add("    exportKernel(");
    function.add(Strings::format("        KernelFor<{},", exportType));
    function.add("                  ThisTier>) noexcept");
    function.openBrace();
    function.add(Strings::format(
        "return {{&{}::{}}};", name.enclosingNamespace, name.function));
    function.closeBrace();

    auto text = NativeSourceBlock {0};
    text.add("namespace esimd");
    text.add("{");
    text.append(function);
    text.add("} // namespace esimd");
    return text;
}

NativeSourceBlock
    NativeKernelEmitter::assemble(const std::optional<KernelExport>& exported) const
{
    auto file = NativeSourceBlock {0};

    file.add("// Generated from a compute kernel; do not edit.");

    if (exported)
        file.add("#include <eacp/GPU/CpuCompute/GeneratedKernel.h>");

    file.add("#include <eacp/GPU/CpuCompute/NativeKernelSupport.h>");

    if (exported)
    {
        file.separate();
        file.add("#include <ESIMD/KernelTiers.h>");
        file.separate();
        file.append(describeKernelSet(exported->setName));
    }

    file.separate();
    file.add(Strings::format("namespace {}", name.enclosingNamespace));
    file.add("{");
    file.add("using namespace eacp::GPU::CpuCompute;");
    file.add("using namespace eacp::GPU::CpuCompute::Native;");
    file.separate();
    file.add("namespace");
    file.add("{");
    file.append(describeStruct());
    file.separate();
    file.append(describeRun());

    if (exported)
    {
        file.separate();
        file.append(describeFunction());
        file.add("} // namespace");
        file.separate();
        file.add(Strings::format("using {} =", exportName()));
        file.add(Strings::format("    GeneratedKernel<GeneratedKernelSets::{},",
                                 exported->setName));
        file.add(Strings::format("                    0x{}ull>;",
                                 Strings::formatHex(exported->identity)));
    }
    else
    {
        file.add("} // namespace");
        file.separate();
        file.append(describeFunction());
    }

    file.add(Strings::format("}} // namespace {}", name.enclosingNamespace));

    if (exported)
    {
        file.separate();
        file.append(describeExport());
    }

    return file;
}

NativeKernelSource
    emitPlannedKernel(const ShaderGraph& graph,
                      const Plan& plan,
                      const NativeKernelName& name,
                      const std::optional<KernelExport>& kernelExport = {})
{
    if (graph.functionCount() > 0 || graph.usesRayQueries())
        return {{}, "the native kernel generator does not support a function call"};

    auto emit = [&](RunLength length)
    { return NativeKernelEmitter {graph, plan, name, kernelExport, length}.emit(); };

    if (runsInBlocks(graph, plan))
        if (auto source = emit(RunLength::Block); source.isValid())
            return source;

    return emit(RunLength::Register);
}

// As long for every identity, so that a name never decides whether lines fit.
NativeKernelName getIdentityName(std::uint64_t identity)
{
    return {"eacp::GPU::CpuCompute::Generated",
            "kernel" + Strings::formatHex(identity)};
}
} // namespace

NativeKernelSource emitNativeKernel(const ShaderGraph& graph,
                                    const NativeKernelName& name)
{
    return emitPlannedKernel(graph, Plan {graph}, name);
}

std::optional<std::uint64_t> identifyNativeKernel(const ShaderGraph& graph,
                                                  const Plan& plan)
{
    constexpr auto anyIdentity = std::uint64_t {0};
    auto source = emitPlannedKernel(graph, plan, getIdentityName(anyIdentity));

    if (!source.isValid())
        return {};

    return Hashing::fnv1a64(source.text);
}

ExportedNativeKernel emitExportedNativeKernel(const ShaderGraph& graph,
                                              std::string_view setName)
{
    auto plan = Plan {graph};
    auto identity = identifyNativeKernel(graph, plan).value_or(0);
    auto kernelExport = KernelExport {identity, std::string {setName}};

    return {emitPlannedKernel(graph, plan, getIdentityName(identity), kernelExport),
            identity};
}

std::string emitNativeKernelRegistrations(const Vector<std::uint64_t>& identities,
                                          std::string_view setName)
{
    auto file = NativeSourceBlock {0};
    file.add("// Generated from compute kernels; do not edit.");

    if (identities.empty())
        return file.text();

    file.add("#include <eacp/GPU/CpuCompute/GeneratedKernel.h>");
    file.add("#include <eacp/GPU/CpuCompute/NativeKernelRegistry.h>");
    file.separate();
    file.add("#include <ESIMD/KernelTiers.h>");
    file.separate();
    file.append(describeKernelSet(setName));
    file.separate();
    file.add("namespace eacp::GPU::CpuCompute::Generated");
    file.add("{");
    file.add("namespace");
    file.add("{");
    file.add("template <std::uint64_t identity>");
    file.add("NativeKernelRegistration registerKernel()");
    file.openBrace();
    file.add("auto kernels = esimd::exportKernels<");
    file.add(Strings::format(
        "    GeneratedKernel<GeneratedKernelSets::{}, identity>>();", setName));
    file.separate();
    file.add("return {identity,");
    file.add("        NativeKernelTiers {kernels.baseline().function,");
    file.add("                           kernels.widest().function}};");
    file.closeBrace();
    file.separate();

    auto ordered = identities;
    std::ranges::sort(ordered);

    for (auto identity: ordered)
    {
        file.add(Strings::format("const auto {}Registration =",
                                 getIdentityName(identity).function));
        file.add(Strings::format("    registerKernel<0x{}ull>();",
                                 Strings::formatHex(identity)));
    }

    file.add("} // namespace");
    file.add("} // namespace eacp::GPU::CpuCompute::Generated");

    return file.text();
}
} // namespace eacp::GPU::CpuCompute
