#include "NativeKernelEmitter.h"

#include "Lanes.h"
#include "NativeKernelPasses.h"
#include "NativeNames.h"
#include "NativeSourceText.h"
#include "Plan.h"

#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Hash.h>
#include <eacp/Core/Utils/Strings.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace eacp::GPU::CpuCompute
{
namespace
{
constexpr auto memberIndent = NativeSourceBlock::indentWidth;
constexpr auto constructorIndent = 2 * NativeSourceBlock::indentWidth;
constexpr auto runIndent = NativeSourceBlock::indentWidth;
constexpr auto blockLoopIndent = 2 * NativeSourceBlock::indentWidth;

// NativeKernelEmitter::scope in the kernel's body, outside every nested block.
constexpr auto bodyScope = 1;

enum class OperationForm
{
    Infix,
    Prefix,
    Member,
    Call,
    VectorCall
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
    {Op::EqMask, OperationForm::Call, "areEqual", "isEqual"},
    {Op::Mix, OperationForm::Call, "mix", "mixed"},
    {Op::Step, OperationForm::Call, "stepAt", "stepped"},
    {Op::Clamp, OperationForm::Call, "clampBetween", "clamped"},
    {Op::Smoothstep, OperationForm::Call, "smoothBetween", "smoothed"},
    {Op::Fma, OperationForm::Call, "fuseMultiplyAdd", "fused"},
    {Op::Pow, OperationForm::Call, "powerOf", "power"},
    {Op::Atan2, OperationForm::Call, "arcTangentOfRatio", "angle"},
    {Op::Dot, OperationForm::VectorCall, "dotProduct", "dot"},
    {Op::Length, OperationForm::VectorCall, "lengthOf", "length"},
    {Op::Distance, OperationForm::VectorCall, "distanceBetween", "distance"},
    {Op::Normalize, OperationForm::VectorCall, "directionOf", "direction"},
    {Op::Cross, OperationForm::VectorCall, "crossProduct", "cross"},
    {Op::Reflect, OperationForm::VectorCall, "reflectAbout", "reflected"},
    {Op::Refract, OperationForm::VectorCall, "refractThrough", "refracted"},
    {Op::FaceForward, OperationForm::VectorCall, "turnAgainst", "facing"},
    {Op::Any, OperationForm::VectorCall, "anyOf", "isAny"},
    {Op::All, OperationForm::VectorCall, "allOf", "isAll"},
    {Op::MatVec, OperationForm::VectorCall, "matrixTimesVector", "product"},
    {Op::VecMat, OperationForm::VectorCall, "vectorTimesMatrix", "product"},
    {Op::MatMat, OperationForm::VectorCall, "matrixTimesMatrix", "product"},
    {Op::Transpose, OperationForm::VectorCall, "transposeOf", "transposed"},
    {Op::Determinant, OperationForm::VectorCall, "determinantOf", "determinant"},
};

// `uniformOperator` divides by the same number in every lane.
struct DivisionSpelling
{
    Op op;
    std::string_view function;
    std::string_view uniformOperator;
    std::string_view name;
};

constexpr DivisionSpelling divisionSpellings[] = {
    {Op::DivU, "unsignedQuotient", "/", "quotient"},
    {Op::RemU, "unsignedRemainder", "%", "remainder"},
    {Op::DivS, "signedQuotient", "/", "quotient"},
    {Op::RemS, "signedRemainder", "%", "remainder"},
};

// Those that take a matrix or give one.
constexpr Op matrixOperations[] = {
    Op::AddF,
    Op::SubF,
    Op::MulF,
    Op::DivF,
    Op::NegF,
    Op::Select,
    Op::Construct,
    Op::MatVec,
    Op::VecMat,
    Op::MatMat,
    Op::MatrixColumn,
    Op::Transpose,
    Op::Determinant,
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
    {MathFunction::Fract, "fractionOf", "fraction"},
    {MathFunction::Sign, "signOf", "sign"},
    {MathFunction::Sqrt, "F32::sqrt", "root"},
    {MathFunction::Rsqrt, "inverseSqrt", "inverseRoot"},
    {MathFunction::Sin, "sineOf", "sine"},
    {MathFunction::Cos, "cosineOf", "cosine"},
    {MathFunction::Tan, "tangentOf", "tangent"},
    {MathFunction::Asin, "arcSineOf", "arcSine"},
    {MathFunction::Acos, "arcCosineOf", "arcCosine"},
    {MathFunction::Atan, "arcTangentOf", "arcTangent"},
    {MathFunction::Sinh, "hyperbolicSineOf", "hyperbolicSine"},
    {MathFunction::Cosh, "hyperbolicCosineOf", "hyperbolicCosine"},
    {MathFunction::Tanh, "hyperbolicTangentOf", "hyperbolicTangent"},
    {MathFunction::Asinh, "areaSineOf", "areaSine"},
    {MathFunction::Acosh, "areaCosineOf", "areaCosine"},
    {MathFunction::Atanh, "areaTangentOf", "areaTangent"},
    {MathFunction::Exp, "exponentialOf", "exponential"},
    {MathFunction::Exp2, "powerOfTwo", "power"},
    {MathFunction::Log, "logarithmOf", "logarithm"},
    {MathFunction::Log2, "binaryLogarithmOf", "binaryLogarithm"},
    {MathFunction::Log10, "decimalLogarithmOf", "decimalLogarithm"},
};

struct HelperSpelling
{
    HelperFunction function;
    std::string_view text;
    std::string_view name;
};

constexpr HelperSpelling helperSpellings[] = {
    {HelperFunction::Erf, "errorFunctionOf", "error"},
    {HelperFunction::Erfc, "complementaryErrorFunctionOf", "complementaryError"},
    {HelperFunction::SaturatingTanh, "hyperbolicTangentOf", "hyperbolicTangent"},
    {HelperFunction::QuantizeToF16, "roundedToHalf", "quantized"},
};

// The function of a whole row that gives what `text` does for each register.
struct BlockFunction
{
    std::string_view text;
    std::string_view rowFunction;
};

constexpr BlockFunction blockFunctions[] = {
    {"sineOf", "esimd::fastSin"},
    {"cosineOf", "esimd::fastCos"},
    {"tangentOf", "esimd::tan"},
    {"arcTangentOf", "esimd::atan"},
    {"arcTangentOfRatio", "esimd::atan2"},
    {"hyperbolicTangentOf", "esimd::tanh"},
    {"exponentialOf", "esimd::exp"},
    {"powerOfTwo", "esimd::exp2"},
    {"logarithmOf", "esimd::log"},
    {"binaryLogarithmOf", "esimd::log2"},
    {"decimalLogarithmOf", "esimd::log10"},
    {"powerOf", "esimd::pow"},
};

// 256 bytes of stack each.
constexpr auto maxBlockRows = 64;

constexpr auto mapEachWord = std::string_view {"mapEachWord"};
constexpr auto readEachLane = std::string_view {"mapEachLane"};
constexpr auto packEachLane = std::string_view {"packEachLane"};
constexpr auto unpackPairs = std::string_view {"unpackEachLane<Float2Lanes>"};
constexpr auto unpackQuads = std::string_view {"unpackEachLane<Float4Lanes>"};

// A call of `text` with the operands whole, or, with an adapter, of the adapter
// with `text`, a function of single lanes, before them.
struct LaneHelperSpelling
{
    HelperFunction function;
    std::string_view adapter;
    std::string_view text;
    std::string_view name;
};

constexpr LaneHelperSpelling laneHelperSpellings[] = {
    {HelperFunction::CountOneBits, mapEachWord, "countOneBits", "bitCount"},
    {HelperFunction::ReverseBits, mapEachWord, "reverseBits", "reversed"},
    {HelperFunction::CountLeadingZeros, mapEachWord, "countLeadingZeros", "zeros"},
    {HelperFunction::CountTrailingZeros, mapEachWord, "countTrailingZeros", "zeros"},
    {HelperFunction::FirstLeadingBitUnsigned, {}, "leadingBitOf", "leadingBit"},
    {HelperFunction::FirstLeadingBitSigned, {}, "leadingBitOf", "leadingBit"},
    {HelperFunction::FirstTrailingBit,
     mapEachWord,
     "firstTrailingBit",
     "trailingBit"},
    {HelperFunction::ExtractBitsUnsigned, {}, "bitFieldOf", "bitField"},
    {HelperFunction::ExtractBitsSigned, {}, "bitFieldOf", "bitField"},
    {HelperFunction::InsertBits, mapEachWord, "insertBits", "inserted"},
    {HelperFunction::ReadHalf, readEachLane, "readHalf", "widened"},
    {HelperFunction::ReadBFloat16, readEachLane, "readBFloat16", "widened"},
    {HelperFunction::ReadInt8, readEachLane, "readInt8", "widened"},
    {HelperFunction::ReadUInt8, readEachLane, "readUInt8", "widened"},
    {HelperFunction::PackHalf2, packEachLane, "packHalf2", "packed"},
    {HelperFunction::PackBFloat16x2, packEachLane, "packBFloat16x2", "packed"},
    {HelperFunction::PackInt8x4, packEachLane, "packInt8x4", "packed"},
    {HelperFunction::PackUInt8x4, packEachLane, "packUInt8x4", "packed"},
    {HelperFunction::PackUnorm8x4, packEachLane, "packUnorm8x4", "packed"},
    {HelperFunction::PackSnorm8x4, packEachLane, "packSnorm8x4", "packed"},
    {HelperFunction::PackUnorm16x2, packEachLane, "packUnorm16x2", "packed"},
    {HelperFunction::PackSnorm16x2, packEachLane, "packSnorm16x2", "packed"},
    {HelperFunction::UnpackHalf2, unpackPairs, "unpackHalf2", "unpacked"},
    {HelperFunction::UnpackBFloat16x2, unpackPairs, "unpackBFloat16x2", "unpacked"},
    {HelperFunction::UnpackUnorm16x2, unpackPairs, "unpackUnorm16x2", "unpacked"},
    {HelperFunction::UnpackSnorm16x2, unpackPairs, "unpackSnorm16x2", "unpacked"},
    {HelperFunction::UnpackInt8x4, unpackQuads, "unpackInt8x4", "unpacked"},
    {HelperFunction::UnpackUInt8x4, unpackQuads, "unpackUInt8x4", "unpacked"},
    {HelperFunction::UnpackInt4x4, unpackQuads, "unpackInt4x4", "unpacked"},
    {HelperFunction::UnpackUInt4x4, unpackQuads, "unpackUInt4x4", "unpacked"},
    {HelperFunction::UnpackUnorm8x4, unpackQuads, "unpackUnorm8x4", "unpacked"},
    {HelperFunction::UnpackSnorm8x4, unpackQuads, "unpackSnorm8x4", "unpacked"},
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
    {ExprKind::VarRead, "a private array or a struct variable"},
    {ExprKind::BufferRead, "a struct record"},
    {ExprKind::ArrayRead, "a constant array"},
    {ExprKind::LocalId, "the local id"},
    {ExprKind::GroupId, "the group id"},
    {ExprKind::GridExtent, "the grid extent"},
    {ExprKind::SharedRead, "threadgroup memory"},
    {ExprKind::SimdGroupIndex, "the SIMD group index"},
    {ExprKind::BuiltIn, "a built-in value"},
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

// The families of the types generated code can hold, in a register or in one for
// each component of a vector or element of a matrix.
struct LaneFamily
{
    ValueFamily family;
    ValueType scalar;
    std::string_view registerName;
    std::string_view vectorPrefix;
};

constexpr LaneFamily laneFamilies[] = {
    {ValueFamily::Float, ValueType::Float, "F32", "Float"},
    {ValueFamily::Int, ValueType::Int, "I32", "Int"},
    {ValueFamily::UInt, ValueType::UInt, "U32", "UInt"},
    {ValueFamily::Bool, ValueType::Bool, "Mask", "Bool"},
};

const LaneFamily* findLaneFamily(ValueType type)
{
    return findIn(laneFamilies, getValueFamily(type), &LaneFamily::family);
}

bool isLaneType(ValueType type)
{
    return findLaneFamily(type) != nullptr;
}

bool isLaneVector(ValueType type)
{
    return isLaneType(type) && !isMatrix(type) && componentCount(type) > 1;
}

bool isLaneScalar(ValueType type)
{
    return isLaneType(type) && componentCount(type) == 1;
}

// What a buffer can hold, a word for each component.
bool isWordType(ValueType type)
{
    return isLaneType(type) && !isMatrix(type) && !isBoolean(type);
}

bool isWordScalar(ValueType type)
{
    return isWordType(type) && isLaneScalar(type);
}

bool isWordVector(ValueType type)
{
    return isWordType(type) && isLaneVector(type);
}

// The type of a vector's components or a matrix's elements, or the type itself.
ValueType getComponentType(ValueType type)
{
    const auto* family = findLaneFamily(type);
    return family != nullptr ? family->scalar : type;
}

std::string_view getTypeSuffix(ValueType type)
{
    if (type == ValueType::Float)
        return "Float";

    return type == ValueType::Int ? "Signed" : "Unsigned";
}

// For a type isLaneType accepts.
std::string getVectorName(ValueType type)
{
    const auto& family = *findLaneFamily(type);

    if (isLaneScalar(type))
        return std::string {family.registerName};

    if (isMatrix(type))
        return Strings::format("{}{}x{}Lanes",
                               family.vectorPrefix,
                               matrixColumns(type),
                               matrixRows(type));

    return Strings::format("{}{}Lanes", family.vectorPrefix, componentCount(type));
}

// A member function of a register, or the function that calls it for each
// component of a vector.
std::string
    getMemberCall(ValueType type, const std::string& value, std::string_view member)
{
    return isLaneVector(type) ? Strings::format("{}({})", member, value)
                              : Strings::format("{}.{}()", value, member);
}

std::string_view getVectorReader(ValueType type)
{
    constexpr std::string_view readers[] = {
        "gatherTwoActive", "gatherThreeActive", "gatherFourActive"};

    return readers[componentCount(type) - 2];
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

// A call of a function of scalars, once per component where `type` is a vector.
NativeExpression makeEachCall(ValueType type,
                              std::string_view function,
                              Vector<std::string> operands)
{
    if (!isLaneVector(type))
        return {std::string {function}, std::move(operands)};

    operands.insert(0, std::string {function});
    return {Strings::format("applyEach<{}>", getVectorName(type)),
            std::move(operands)};
}

// A call that costs less for a whole row than for each register.
struct MathCall
{
    const BlockFunction* function = nullptr;
    std::string_view name;
};

std::optional<MathCall>
    findMathCall(const ShaderGraph& graph, const Plan& plan, int id)
{
    const auto& node = plan.node(id);
    auto asBlock = [](const auto* spelling) -> std::optional<MathCall>
    {
        if (spelling == nullptr)
            return {};

        const auto* function =
            findIn(blockFunctions, spelling->text, &BlockFunction::text);

        if (function == nullptr)
            return {};

        return MathCall {function, spelling->name};
    };

    if (!isLaneType(graph.expr(id).type) || isMatrix(graph.expr(id).type))
        return {};

    if (node.op == Op::UnaryMath)
        return asBlock(findIn(mathSpellings,
                              static_cast<MathFunction>(node.sub),
                              &MathSpelling::function));

    if (node.op == Op::Helper)
        return asBlock(findIn(helperSpellings,
                              static_cast<HelperFunction>(node.sub),
                              &HelperSpelling::function));

    return asBlock(findIn(operationSpellings, node.op, &OperationSpelling::op));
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

class NativeKernelEmitter
{
public:
    NativeKernelEmitter(const ShaderGraph& graphToRead,
                        const Plan& planToRead,
                        const NativeKernelName& nameToUse,
                        std::optional<std::uint64_t> identityToRegister,
                        const Vector<KernelPassItem>& passItemsToUse)
        : graph(graphToRead)
        , plan(planToRead)
        , name(nameToUse)
        , registeredIdentity(identityToRegister)
        , passItems(passItemsToUse)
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
        ValueType type = ValueType::UInt;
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

    // A value the generated code can name again, while the local variables it was
    // computed from are not assigned.
    struct KnownValue
    {
        NativeExpression expression;
        std::string name;
        int scope = 0;
    };

    // The lines run once for a block, then one loop over its registers, then the
    // calls that run on its rows.
    struct Pass
    {
        explicit Pass(int loopDepth)
            : shared(runIndent + loopDepth * NativeSourceBlock::indentWidth)
        {
            enterLoop(loopDepth);
        }

        void enterLoop(int loopDepth)
        {
            depth = loopDepth;
            body = NativeSourceBlock {blockLoopIndent
                                      + depth * NativeSourceBlock::indentWidth};
        }

        NativeSourceBlock shared;
        NativeSourceBlock body {blockLoopIndent};
        Vector<NativeExpression> calls;

        // The number of loops around `body`.
        int depth = 0;
        bool closesLoop = false;
    };

    // A loop with passes of its own, end excluded.
    struct PassLoop
    {
        bool contains(int pass) const { return pass >= begin && pass < end; }

        int begin = 0;
        int end = 0;
        Vector<const LaneFrame*> outerFrames;
    };

    // A value or a local variable a later pass can name, once a row has it.
    struct PassValue
    {
        std::string name;
        std::string row;
        ValueType type = ValueType::Float;
        int firstPass = 0;

        // Those after which the row no longer has the value.
        Vector<int> changingPasses;
        bool isRowUsed = false;
    };

    void refuse(std::string_view construct);
    bool isRefused() const { return !reason.empty(); }

    void checkDispatch();
    void nameResources();
    void emitConstructor();
    void emitRun();

    bool runsInPasses() const { return !passItems.empty(); }
    int currentPass() const { return passes.size() - 1; }
    void emitPasses(LaneFrame& root);
    void emitPassItem(const KernelPassItem& item, LaneFrame& root);
    void emitPassStep(const KernelPassItem& item, LaneFrame& root);
    void emitLoopEdge(const KernelPassItem& item);
    void openPassLoop(const Plan::Step& step);
    void closePassLoop();
    void emitBlockCall(int id, const MathCall& call);
    PassValue& addPassValue(const std::string& valueName, ValueType type);
    void noteDefined(const std::string& valueName, ValueType type);
    void noteAssigned(const std::string& variable);
    bool isNamedAfter(const PassValue& value, int pass) const;
    void findUsedRows();
    void joinPasses();
    void joinPass(int which);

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
    void findUnneededIndices();
    void findJoinedStores(int block);

    std::string maskOf(const LaneFrame& frame);
    std::string narrow(const LaneFrame& frame, int condition);
    const std::string& localName(int slot);

    NativeSourceBlock& lines()
    {
        if (isConstructing)
            return constructorLines;

        if (passes.empty())
            return runLines;

        return isSharing ? passes.back().shared : passes.back().body;
    }

    void emitNode(int id);
    bool emitSpelled(int id);
    // A null `spelling` refuses the kernel.
    template <typename Spelling>
    void emitCall(int id, const Spelling* spelling);
    void emitMath(int id);
    void emitHelper(int id);
    void emitCopyBits(int id);
    void emitSignedMagnitude(int id);
    void emitShift(int id);
    void emitDivision(int id);
    void emitComparison(int id);
    void emitSelect(int id);
    void emitFromMask(int id);
    void emitRead(int id);
    void emitAtomicLoad(int id);
    void emitVectorRead(int id);
    void emitConstruct(int id);
    void emitMatrixConstruct(int id);
    void emitMatrixColumn(int id);
    void emitSwizzle(int id);
    bool usesMatrix(int id) const;
    void define(int id, std::string_view operation, const NativeExpression& value);

    // False when a known value serves instead.
    bool defineAs(int id, std::string_view wanted, const NativeExpression& value);

    // True when the node is given the name of a known value.
    bool reuseKnownValue(int id, const NativeExpression& value);
    void nameValue(int id, std::string_view wanted, const NativeExpression& value);

    bool isRepeatable(int id) const;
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
    std::string readingMask();
    std::string argumentAs(int id, int which, ValueType type);

    // As argumentAs, but a scalar stands for each component of a vector.
    std::string operandAs(int id, int which, ValueType type);

    NativeExpression makeInfix(int id, ValueType type, std::string_view operation);

    NativeExpression makeCall(int id, ValueType type, std::string_view function);

    // A call of a function that takes its operands whole.
    NativeExpression makeVectorCall(int id, std::string_view function);

    std::string uniformValue(int slot);
    bool isUniformDivisor(int id, ValueType dividend) const;
    std::string uniformDivisorOf(int id);
    std::string constantValue(ValueType type, Word word);
    const std::string& buffer(int slot);

    std::string structName() const
    {
        return Strings::capitalize(name.function) + "Kernel";
    }
    std::string_view runParameters() const
    {
        return runsInPasses() ? "Word firstThread, Word threadCount"
                              : "Word thread, Word activeLanes";
    }
    Vector<Member> describeMembers() const;
    NativeSourceBlock describeStruct() const;
    NativeSourceBlock describeRun() const;
    NativeSourceBlock describeFunction() const;
    NativeSourceBlock describeRegistration() const;
    NativeSourceBlock assemble() const;

    const ShaderGraph& graph;
    const Plan& plan;
    NativeKernelName name;
    std::optional<std::uint64_t> registeredIdentity;

    // Empty where each register runs the whole kernel at once.
    const Vector<KernelPassItem>& passItems;
    Vector<Pass> passes;
    Vector<PassValue> passValues;

    // Each before those nested in it, and those open now, by index.
    Vector<PassLoop> passLoops;
    Vector<int> openPassLoops;

    // While emitting a pass's shared lines.
    bool isSharing = false;
    const Plan::Step* scheduledStep = nullptr;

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

    // The name a node's value has at this point of the kernel, by node id.
    Vector<std::string> values;

    // The nodes no generated line names, by node id.
    Vector<char> isUnneeded;

    // The stores an earlier one's line writes too, by step id.
    Vector<char> isJoined;

    NativeSourceBlock constructorLines {constructorIndent};
    NativeSourceBlock runLines {runIndent};
};

NativeKernelSource NativeKernelEmitter::emit()
{
    checkDispatch();

    if (isRefused())
        return {{}, reason};

    nameResources();
    findUnneededIndices();

    emitConstructor();
    emitRun();

    if (!hasStore)
        refuse("a kernel that stores nothing");

    if (isRefused())
        return {{}, reason};

    auto file = assemble();

    if (!file.fitsColumns())
    {
        refuse("names this long or blocks this deep");
        return {{}, reason};
    }

    return {file.text(), {}};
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

    if (runsInPasses())
        emitPasses(root);
    else
        emitBlock(plan.rootBlock(), root, false);
}

void NativeKernelEmitter::emitPasses(LaneFrame& root)
{
    readingFrame = &root;
    enterScope();
    auto previousKind = KernelPassItemKind::Step;

    for (const auto& item: passItems)
    {
        if (isRefused())
            return;

        while (currentPass() < item.pass)
            passes.create(openPassLoops.size());

        isSharing = item.isShared;

        if (item.kind != KernelPassItemKind::Node
            || previousKind != KernelPassItemKind::Node)
            lines().separate();

        previousKind = item.kind;
        emitPassItem(item, root);
        isSharing = false;
    }

    leaveScope();
    readingFrame = nullptr;
    joinPasses();
}

void NativeKernelEmitter::emitPassItem(const KernelPassItem& item, LaneFrame& root)
{
    if (item.kind == KernelPassItemKind::Node)
    {
        auto call = findMathCall(graph, plan, item.node);

        if (call.has_value() && !item.isShared)
            emitBlockCall(item.node, *call);
        else
            emitNode(item.node);
    }
    else if (item.kind != KernelPassItemKind::Step)
    {
        emitLoopEdge(item);
    }
    else if (!isJoined[plan.blockStep(item.position)])
    {
        emitPassStep(item, root);
    }
}

void NativeKernelEmitter::emitLoopEdge(const KernelPassItem& item)
{
    const auto& step = plan.step(plan.blockStep(item.position));

    switch (item.kind)
    {
        case KernelPassItemKind::OpenLoop:
            openPassLoop(step);
            return;
        case KernelPassItemKind::ExitLoopUnless:
            if (!isConstantTrue(step.value))
                lines().addGuarded(Strings::format("!{}.any()", valueOf(step.value)),
                                   "break;");
            return;
        case KernelPassItemKind::ExitLoopIf:
            lines().addGuarded(Strings::format("{}.any()", valueOf(step.value)),
                               "break;");
            return;
        default:
            closePassLoop();
            return;
    }
}

void NativeKernelEmitter::openPassLoop(const Plan::Step& step)
{
    lines().add("while (true)");
    lines().openBrace();
    forgetValuesAssignedIn(step);
    enterScope();

    auto loop = PassLoop {};
    loop.begin = currentPass();
    loop.outerFrames = EA::Vectors::transform(
        locals, [](const Local& local) { return local.frame; });

    openPassLoops.add(passLoops.size());
    passLoops.add(loop);
    passes.back().enterLoop(openPassLoops.size());
}

void NativeKernelEmitter::closePassLoop()
{
    auto& loop = passLoops[openPassLoops.back()];
    loop.end = currentPass();

    for (auto slot = 0; slot < locals.size(); ++slot)
        locals[slot].frame = loop.outerFrames[slot];

    openPassLoops.pop_back();
    leaveScope();
    lines().closeBrace();

    passes.back().enterLoop(openPassLoops.size());
    passes.back().closesLoop = true;
}

// The step's scheduled nodes are pass items of their own.
void NativeKernelEmitter::emitPassStep(const KernelPassItem& item, LaneFrame& root)
{
    const auto& step = plan.step(plan.blockStep(item.position));

    if (countRecordStores(item.position, item.blockEnd) > 0)
    {
        emitVectorStore(step, step.record, root);
        return;
    }

    scheduledStep = &step;
    emitStep(step, root);
    scheduledStep = nullptr;
}

void NativeKernelEmitter::emitBlockCall(int id, const MathCall& call)
{
    auto type = graph.expr(id).type;
    auto value = makeCall(id, type, call.function->text);

    if (isRefused() || reuseKnownValue(id, value))
        return;

    nameValue(id, Strings::concat(call.name, ++operationCount), value);

    auto addOperandRow = [&](const std::string& rowName, int which)
    {
        auto& operand = addPassValue(rowName, type);
        operand.isRowUsed = true;
        lines().addStatement(
            {operand.row + ".store", {"lane", operandAs(id, which, type)}});
        return operand.row;
    };

    auto operation = NativeExpression {
        "mapRow",
        {std::string {call.function->rowFunction}, addOperandRow(values[id], 0)}};

    if (plan.node(id).argCount == 2)
    {
        operation.callee = "zipRows";
        operation.parts.add(addOperandRow(names.claim(values[id] + "Right"), 1));
    }

    operation.parts.add("threadCount");
    passes.back().calls.add(operation);
}

NativeKernelEmitter::PassValue&
    NativeKernelEmitter::addPassValue(const std::string& valueName, ValueType type)
{
    auto row = names.claim(valueName + "Row");
    return passValues.add({valueName, row, type, currentPass(), {}, false});
}

void NativeKernelEmitter::noteDefined(const std::string& valueName, ValueType type)
{
    if (passes.empty() || isSharing || scope != bodyScope + openPassLoops.size())
        return;

    addPassValue(valueName, type).changingPasses.add(currentPass());
}

void NativeKernelEmitter::noteAssigned(const std::string& variable)
{
    for (auto& value: passValues)
        if (value.name == variable && !value.changingPasses.contains(currentPass()))
            value.changingPasses.add(currentPass());
}

// After a pass in a loop come the loop's first ones again, for a value from before
// the loop.
bool NativeKernelEmitter::isNamedAfter(const PassValue& value, int pass) const
{
    auto isNamedIn = [&](int first, int end)
    {
        for (auto which = first; which < end; ++which)
            if (passes[which].body.names(value.name))
                return true;

        return false;
    };

    auto repeats = std::ranges::find_if(
        passLoops,
        [&](const PassLoop& loop)
        { return loop.contains(pass) && !loop.contains(value.firstPass); });

    return isNamedIn(pass + 1, passes.size())
           || (repeats != passLoops.end() && isNamedIn(repeats->begin, pass + 1));
}

void NativeKernelEmitter::findUsedRows()
{
    auto rowCount = 0;

    for (auto& value: passValues)
    {
        value.isRowUsed |= isNamedAfter(value, value.firstPass);
        rowCount += value.isRowUsed ? componentCount(value.type) : 0;
    }

    if (rowCount > maxBlockRows)
        refuse("this many values kept from one pass to the next");
}

void NativeKernelEmitter::joinPasses()
{
    findUsedRows();

    for (const auto& value: passValues)
        if (value.isRowUsed)
            runLines.add(Strings::format(
                "BlockRow<{}> {};", getVectorName(value.type), value.row));

    for (auto which = 0; which < passes.size(); ++which)
        joinPass(which);
}

void NativeKernelEmitter::joinPass(int which)
{
    const auto& pass = passes[which];
    auto usesMask = pass.body.names("active");
    auto usesLanes = pass.body.names("threadLanes");
    auto depthIndent = pass.depth * NativeSourceBlock::indentWidth;
    auto text = NativeSourceBlock {runIndent + depthIndent};
    auto loop = NativeSourceBlock {blockLoopIndent + depthIndent};

    if (!pass.closesLoop)
        runLines.separate();

    text.append(pass.shared);
    text.separate();

    if (usesLanes || pass.body.names("thread"))
        loop.add("auto thread = firstThread + lane;");

    if (usesMask || pass.body.names("activeLanes"))
        loop.add("auto activeLanes = std::min(threadCount - lane, laneCount);");

    if (usesMask)
        loop.add("auto active = leadingLanes(activeLanes);");

    if (usesLanes)
        loop.add("auto threadLanes = U32::laneIndices(thread);");

    for (const auto& value: passValues)
        if (value.firstPass < which && pass.body.names(value.name))
            loop.declare(value.name, {value.row + ".load", {"lane"}});

    loop.separate();
    loop.append(pass.body);
    loop.separate();

    for (const auto& value: passValues)
        if (value.changingPasses.contains(which) && isNamedAfter(value, which))
            loop.addStatement({value.row + ".store", {"lane", value.name}});

    if (!loop.isEmpty())
    {
        text.add(
            "for (auto lane = Word {0}; lane < threadCount; lane += laneCount)");
        text.openBrace();
        text.append(loop);
        text.closeBrace();
    }

    for (const auto& call: pass.calls)
        text.addStatement(call);

    runLines.append(text);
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
    if (step.scheduleBegin == step.scheduleEnd || &step == scheduledStep)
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
    else if (!isLaneType(type))
        refuse(Strings::format("a local variable of type {}", typeName(type)));

    if (isRefused())
        return;

    emitSchedule(step);
    auto value = valueOf(step.value);
    auto& local = locals[step.slot];
    local.name = names.claim("variable");
    local.frame = &frame;
    lines().declare(local.name, makeText(value));
    noteDefined(local.name, type);
}

// A lane outside the frame the variable was declared in never reads it again, so
// an assignment by the whole of that frame needs no mask.
void NativeKernelEmitter::emitAssign(const Plan::Step& step, LaneFrame& frame)
{
    const auto& variable = localName(step.slot);

    if (isRefused())
        return;

    emitSchedule(step);
    auto value = valueOf(step.value);

    if (locals[step.slot].frame == &frame)
        lines().assign(variable, makeText(value));
    else
        lines().addStatement({"assign", {variable, value, maskOf(frame)}});

    forgetValuesOf(variable);
    noteAssigned(variable);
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

// Marks the stores after the first of each run that emitRecordStore writes with
// one call.
void NativeKernelEmitter::findJoinedStores(int block)
{
    if (block < 0)
        return;

    const auto& range = plan.block(block);

    for (auto at = range.begin; at < range.end; ++at)
    {
        const auto& step = plan.step(plan.blockStep(at));
        findJoinedStores(step.body);
        findJoinedStores(step.elseBody);
        findJoinedStores(step.continuing);

        for (auto left = countRecordStores(at, range.end) - 1; left > 0; --left)
            isJoined[plan.blockStep(++at)] = true;
    }
}

// The indices that only joined stores name.
void NativeKernelEmitter::findUnneededIndices()
{
    isJoined.resize(plan.stepCount(), false);
    findJoinedStores(plan.rootBlock());
    isUnneeded.resize(graph.nodeCount(), false);

    for (auto which = 0; which < plan.stepCount(); ++which)
        if (isJoined[which])
            isUnneeded[plan.step(which).index] = true;

    for (auto which = 0; which < plan.stepCount(); ++which)
    {
        const auto& step = plan.step(which);

        if (isJoined[which])
            continue;

        for (auto id: {step.index, step.value, step.compare})
            if (id >= 0)
                isUnneeded[id] = false;
    }

    for (auto user = 0; user < graph.nodeCount(); ++user)
        if (plan.node(user).used)
            for (auto id: graph.expr(user).args)
                isUnneeded[id] = false;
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
    else if (!isWordScalar(plan.element(step.slot)))
        refuse(Strings::format("a store to a {} buffer",
                               typeName(plan.element(step.slot))));
    else if (!isWordType(type))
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
        lines().addStatement(
            {isAtomic ? "atomicStore" : "scatterActive",
             {output, valueAs(step.index, ValueType::UInt), value, maskOf(frame)}});
    else if (frame.isWhole)
        lines().addStatement(
            {"storeLanes", {output, "thread", value, "activeLanes"}});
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
    lines().addStatement(
        {"scatterVector", {buffer(step.slot), elements, value, maskOf(frame)}});
}

int NativeKernelEmitter::countRecordStores(int at, int end) const
{
    const auto& first = plan.step(plan.blockStep(at));

    if (first.kind != StatementKind::Store || first.record < 0
        || !isWordVector(graph.expr(first.record).type))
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

// The steps after the first repeat its schedule's values that are not pure.
void NativeKernelEmitter::emitRecordStore(int at, int count, LaneFrame& frame)
{
    const auto& first = plan.step(plan.blockStep(at));
    emitSchedule(first);

    for (auto next = at + 1; next < at + count; ++next)
    {
        const auto& step = plan.step(plan.blockStep(next));

        for (auto i = step.scheduleBegin; i < step.scheduleEnd && !isRefused(); ++i)
            if (auto id = plan.schedule()[i]; graph.isPure(id))
                emitNode(id);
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
    if (isUnneeded[id])
        return;

    const auto& node = plan.node(id);
    const auto& expr = graph.expr(id);

    if (!isLaneType(expr.type))
    {
        refuse(Strings::format("a value of type {}", typeName(expr.type)));
        return;
    }

    if (usesMatrix(id)
        && findIn(matrixOperations, node.op, std::identity {}) == nullptr)
    {
        refuse(Strings::format("{} with a matrix", describeExpression(expr)));
        return;
    }

    if (emitSpelled(id))
        return;

    switch (node.op)
    {
        case Op::UnaryMath:
            emitMath(id);
            return;
        case Op::Helper:
            emitHelper(id);
            return;
        case Op::AbsS:
            emitSignedMagnitude(id);
            return;
        case Op::CopyBits:
            emitCopyBits(id);
            return;
        case Op::Shl:
        case Op::ShrU:
        case Op::ShrS:
            emitShift(id);
            return;
        case Op::DivU:
        case Op::RemU:
        case Op::DivS:
        case Op::RemS:
            emitDivision(id);
            return;
        case Op::Xor:
            define(id, "isDifferent", makeCall(id, expr.type, "areDifferent"));
            return;
        case Op::CmpF:
        case Op::CmpU:
        case Op::CmpS:
            emitComparison(id);
            return;
        case Op::Select:
            emitSelect(id);
            return;
        case Op::FloatFromMask:
        case Op::IntFromMask:
            emitFromMask(id);
            return;
        case Op::BufferRead:
            emitRead(id);
            return;
        case Op::AtomicLoad:
            emitAtomicLoad(id);
            return;
        case Op::BufferVectorRead:
            emitVectorRead(id);
            return;
        case Op::Construct:
            emitConstruct(id);
            return;
        case Op::MatrixColumn:
            emitMatrixColumn(id);
            return;
        case Op::Swizzle:
            emitSwizzle(id);
            return;
        default:
            refuse(describeExpression(expr));
            return;
    }
}

bool NativeKernelEmitter::emitSpelled(int id)
{
    const auto& node = plan.node(id);
    const auto* spelling =
        findIn(operationSpellings, node.op, &OperationSpelling::op);
    auto type = graph.expr(id).type;
    auto isBoolDifference = node.op == Op::Xor && isBoolean(type);

    if (spelling == nullptr || isBoolDifference)
        return false;

    auto value = NativeExpression {};

    switch (spelling->form)
    {
        case OperationForm::Infix:
            value = makeInfix(id, type, spelling->text);
            break;
        case OperationForm::Prefix:
            value = makeText(std::string {spelling->text} + argumentAs(id, 0, type));
            break;
        case OperationForm::Member:
            value = makeText(
                getMemberCall(type, valueOf(argumentOf(id, 0)), spelling->text));
            break;
        case OperationForm::Call:
            value = makeCall(id, type, spelling->text);
            break;
        case OperationForm::VectorCall:
            value = makeVectorCall(id, spelling->text);
            break;
    }

    define(id, spelling->name, value);
    return true;
}

template <typename Spelling>
void NativeKernelEmitter::emitCall(int id, const Spelling* spelling)
{
    if (spelling == nullptr)
        refuse(describeExpression(graph.expr(id)));
    else
        define(
            id, spelling->name, makeCall(id, graph.expr(id).type, spelling->text));
}

void NativeKernelEmitter::emitMath(int id)
{
    auto function = static_cast<MathFunction>(plan.node(id).sub);
    emitCall(id, findIn(mathSpellings, function, &MathSpelling::function));
}

void NativeKernelEmitter::emitHelper(int id)
{
    auto function = static_cast<HelperFunction>(plan.node(id).sub);
    const auto* spelling =
        findIn(laneHelperSpellings, function, &LaneHelperSpelling::function);

    if (spelling == nullptr)
    {
        emitCall(id, findIn(helperSpellings, function, &HelperSpelling::function));
        return;
    }

    auto call = makeVectorCall(id, spelling->text);

    if (!spelling->adapter.empty())
    {
        call.callee = spelling->adapter;
        call.parts.insert(0, std::string {spelling->text});
    }

    define(id, spelling->name, call);
}

void NativeKernelEmitter::emitCopyBits(int id)
{
    auto source = argumentType(id, 0);
    auto target = graph.expr(id).type;
    auto value = valueOf(argumentOf(id, 0));

    if (!isWordType(source) || !isWordType(target))
        refuse(describeExpression(graph.expr(id)));
    else if (source == target)
        values[id] = value;
    else if (getComponentType(target) == ValueType::Float)
        define(id,
               "bits",
               {isLaneVector(target) ? "floatBitsOf" : "F32::fromBits", {value}});
    else
        define(id,
               "bits",
               makeText(getMemberCall(target,
                                      value,
                                      isSignedInteger(target) ? "asSigned"
                                                              : "asUnsigned")));
}

void NativeKernelEmitter::emitSignedMagnitude(int id)
{
    auto type = graph.expr(id).type;
    auto value = argumentAs(id, 0, type);
    define(id, "magnitude", makeEachCall(type, "I32::max", {value, "-" + value}));
}

void NativeKernelEmitter::emitShift(int id)
{
    auto type = graph.expr(id).type;
    auto operation = plan.node(id).op == Op::Shl ? "<<" : ">>";
    const auto& amount = graph.expr(argumentOf(id, 1));

    if (amount.kind != ExprKind::Constant)
    {
        define(id, "shifted", makeInfix(id, type, operation));
        return;
    }

    auto shifted = argumentAs(id, 0, type);
    define(id,
           "shifted",
           {{}, {shifted, Strings::format("{} {}", operation, amount.index & 31)}});
}

void NativeKernelEmitter::emitDivision(int id)
{
    auto type = graph.expr(id).type;
    auto divisor = argumentOf(id, 1);
    const auto& spelling =
        *findIn(divisionSpellings, plan.node(id).op, &DivisionSpelling::op);

    if (!isUniformDivisor(divisor, type))
    {
        define(id, spelling.name, makeCall(id, type, spelling.function));
        return;
    }

    auto dividend = argumentAs(id, 0, type);
    define(id,
           spelling.name,
           {{},
            {dividend,
             Strings::format(
                 "{} {}", spelling.uniformOperator, uniformDivisorOf(divisor))}});
}

void NativeKernelEmitter::emitComparison(int id)
{
    auto relation = static_cast<Relation>(plan.node(id).sub);
    const auto* spelling =
        findIn(relationSpellings, relation, &RelationSpelling::relation);

    define(id, spelling->name, makeInfix(id, argumentType(id, 0), spelling->text));
}

void NativeKernelEmitter::emitSelect(int id)
{
    auto type = graph.expr(id).type;

    define(id,
           "selected",
           {"select",
            {argumentAs(id, 0, ValueType::Bool),
             operandAs(id, 1, type),
             operandAs(id, 2, type)}});
}

void NativeKernelEmitter::emitFromMask(int id)
{
    auto type = graph.expr(id).type;

    if (isLaneVector(type))
    {
        refuse("a conversion of a Bool vector");
        return;
    }

    auto one = type == ValueType::Float ? Lanes::toWord(1.0f) : Word {1};
    auto condition = argumentAs(id, 0, ValueType::Bool);
    auto whenTrue = constantValue(type, one);
    auto whenFalse = constantValue(type, 0);

    define(id, "converted", {"select", {condition, whenTrue, whenFalse}});
}

void NativeKernelEmitter::emitRead(int id)
{
    auto slot = plan.node(id).immediate;
    auto index = argumentOf(id, 0);
    auto isOwnElement = isThreadId(index);

    auto type = plan.element(slot);

    if (!isWordScalar(type))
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
        value = {getReader("loadLanes", type), {source, "thread"}};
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
    auto type = graph.expr(id).type;
    auto element = plan.element(slot);

    if (element != getComponentType(type))
    {
        refuse(Strings::format("a vector read of a {} buffer", typeName(element)));
        return;
    }

    auto source = buffer(slot);

    defineAs(id,
             source + "Value",
             {getReader(getVectorReader(type), element),
              {source, argumentAs(id, 0, ValueType::UInt), readingMask()}});
}

bool NativeKernelEmitter::usesMatrix(int id) const
{
    for (auto which = 0; which < plan.node(id).argCount; ++which)
        if (isMatrix(argumentType(id, which)))
            return true;

    return isMatrix(graph.expr(id).type);
}

void NativeKernelEmitter::emitMatrixConstruct(int id)
{
    auto type = graph.expr(id).type;
    auto columns = Vector<std::string> {};

    if (plan.node(id).argCount != matrixColumns(type))
    {
        refuse("a matrix made from anything but its columns");
        return;
    }

    for (auto which = 0; which < matrixColumns(type); ++which)
        columns.add(argumentAs(id, which, matrixColumnType(type)));

    define(id, "matrix", {getVectorName(type), columns, true});
}

// An index past either end names the first or the last column.
void NativeKernelEmitter::emitMatrixColumn(int id)
{
    auto matrix = valueOf(argumentOf(id, 0));
    const auto& index = graph.expr(argumentOf(id, 1));

    if (index.kind != ExprKind::Constant)
    {
        define(id, "column", {"columnAt", {matrix, valueOf(argumentOf(id, 1))}});
        return;
    }

    auto last = matrixColumns(argumentType(id, 0)) - 1;
    auto isPastEnd = isUnsignedInteger(index.type) && index.index < 0;
    auto column = isPastEnd ? last : std::clamp(index.index, 0, last);
    values[id] = Strings::format("{}.{}", matrix, componentNames[column]);
}

void NativeKernelEmitter::emitConstruct(int id)
{
    if (isMatrix(graph.expr(id).type))
    {
        emitMatrixConstruct(id);
        return;
    }

    auto components = Vector<std::string> {};
    auto componentType = getComponentType(graph.expr(id).type);

    for (auto which = 0; which < plan.node(id).argCount; ++which)
    {
        auto type = argumentType(id, which);

        if (!isLaneVector(type) || getComponentType(type) != componentType)
        {
            components.add(argumentAs(id, which, componentType));
            continue;
        }

        auto vector = valueOf(argumentOf(id, which));

        for (auto component: componentNames.substr(0, componentCount(type)))
            components.add(Strings::format("{}.{}", vector, component));
    }

    define(id, "vector", {getVectorName(graph.expr(id).type), components, true});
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

    auto vector = valueOf(argumentOf(id, 0));
    auto components = Vector<std::string> {};

    for (auto which = 0; which < node.components; ++which)
    {
        auto component = node.swizzle[static_cast<std::size_t>(which)];
        components.add(Strings::format("{}.{}", vector, componentNames[component]));
    }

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
    if (reuseKnownValue(id, value))
        return false;

    nameValue(id, wanted, value);

    if (!isConstructing)
    {
        lines().declare(values[id], value);
        noteDefined(values[id], graph.expr(id).type);
        return true;
    }

    members.add({getVectorName(graph.expr(id).type), values[id], {}});
    lines().assign(values[id], value);
    return true;
}

bool NativeKernelEmitter::reuseKnownValue(int id, const NativeExpression& value)
{
    if (!isRepeatable(id))
        return false;

    auto isSame = [text = value.flat()](const KnownValue& known)
    { return known.expression.flat() == text; };

    auto known = std::ranges::find_if(knownValues, isSame);

    if (known == knownValues.end())
        return false;

    values[id] = known->name;
    return true;
}

void NativeKernelEmitter::nameValue(int id,
                                    std::string_view wanted,
                                    const NativeExpression& value)
{
    values[id] = names.claim(wanted);

    if (isRepeatable(id))
        knownValues.add({value, values[id], scope});
}

// Whether computing it again gives the same value, but for assigned variables.
bool NativeKernelEmitter::isRepeatable(int id) const
{
    const auto& node = plan.node(id);
    auto readsBuffer = node.op == Op::BufferRead || node.op == Op::BufferVectorRead;

    return node.op != Op::AtomicLoad
           && (!readsBuffer || plan.access(node.immediate) == BufferAccess::Read);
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

    auto isUniform = expr.kind == ExprKind::Uniform;
    auto canHoldMany = isUniform || expr.kind == ExprKind::VarRead;
    auto isHeld = isLaneScalar(expr.type) || (canHoldMany && isLaneType(expr.type));

    if (!isHeld || (isUniform && isBoolean(expr.type)))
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
                                                std::string_view operation)
{
    auto left = operandAs(id, 0, type);
    auto right = operandAs(id, 1, type);
    return {{}, {left, Strings::format("{} {}", operation, right)}};
}

NativeExpression
    NativeKernelEmitter::makeCall(int id, ValueType type, std::string_view function)
{
    auto operands = Vector<std::string> {};

    for (auto which = 0; which < plan.node(id).argCount; ++which)
        operands.add(operandAs(id, which, type));

    return makeEachCall(type, function, operands);
}

NativeExpression NativeKernelEmitter::makeVectorCall(int id,
                                                     std::string_view function)
{
    auto call = NativeExpression {std::string {function}, {}};

    for (auto which = 0; which < plan.node(id).argCount; ++which)
        call.parts.add(valueOf(argumentOf(id, which)));

    return call;
}

std::string NativeKernelEmitter::readingMask()
{
    return readingFrame != nullptr ? maskOf(*readingFrame)
                                   : constantValue(ValueType::Bool, 1);
}

std::string NativeKernelEmitter::argumentAs(int id, int which, ValueType type)
{
    return valueAs(argumentOf(id, which), type);
}

std::string NativeKernelEmitter::operandAs(int id, int which, ValueType type)
{
    auto isWidened = !isLaneScalar(type) && isLaneScalar(argumentType(id, which));
    return argumentAs(id, which, isWidened ? getComponentType(type) : type);
}

std::string NativeKernelEmitter::valueAs(int id, ValueType type)
{
    auto given = graph.expr(id).type;
    auto value = valueOf(id);

    if (given == type)
        return value;

    if (componentCount(given) == componentCount(type))
    {
        if (isSignedInteger(given) && isUnsignedInteger(type))
            return getMemberCall(type, value, "asUnsigned");

        if (isUnsignedInteger(given) && isSignedInteger(type))
            return getMemberCall(type, value, "asSigned");
    }

    refuse(Strings::format("a {} used as a {}", typeName(given), typeName(type)));
    return {};
}

std::string NativeKernelEmitter::uniformValue(int slot)
{
    auto& uniform = uniforms[slot];

    if (!uniform.used)
    {
        auto type = plan.uniformType(slot);
        auto reader = std::string {"uniformUInt"};

        if (!isLaneScalar(type))
            reader = Strings::format("uniformLanes<{}>", getVectorName(type));
        else if (type == ValueType::Float)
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

bool NativeKernelEmitter::isUniformDivisor(int id, ValueType dividend) const
{
    const auto& expr = graph.expr(id);
    auto isUniform =
        expr.kind == ExprKind::Uniform || expr.kind == ExprKind::Constant;
    return isUniform && expr.type == getComponentType(dividend);
}

// For an expression isUniformDivisor accepts.
std::string NativeKernelEmitter::uniformDivisorOf(int id)
{
    const auto& expr = graph.expr(id);

    for (const auto& divisor: divisors)
        if (divisor.kind == expr.kind && divisor.type == expr.type
            && divisor.index == expr.index)
            return divisor.name;

    auto isUniform = expr.kind == ExprKind::Uniform;
    auto isSigned = isSignedInteger(expr.type);
    auto word = getConstantWord(expr);
    auto base =
        isUniform ? uniforms[expr.index].name : getConstantName(expr.type, word);
    auto divisor = names.claim(base + "Divisor");
    divisors.add({expr.kind, expr.type, expr.index, divisor});

    auto reader = isSigned ? "signedUniformDivisor" : "uniformDivisor";
    auto initializer = isUniform ? Strings::format("{}(dispatch, {})",
                                                   reader,
                                                   plan.uniformOffset(expr.index))
                                 : Strings::format("{}u", word);
    members.add({isSigned ? "SignedUniformDivisor" : "UniformDivisor",
                 divisor,
                 initializer});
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

    for (const auto& constant: constants)
        if (constant.usedByRun)
            text.declare(constant.name,
                         makeText(getConstantText(constant.type, constant.word)));

    text.separate();

    if (usesActiveMask && !runsInPasses())
        text.add("auto active = leadingLanes(activeLanes);");

    if (usesThreadLanes && !runsInPasses())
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

    if (runsInPasses())
    {
        text.add("forEachBlock(threads,");
        text.add("             [&](Word firstThread, Word threadCount)");
        text.add("             { kernel.run(firstThread, threadCount); });");
    }
    else
    {
        text.add("forEachRegister(threads,");
        text.add("                [&](Word thread, Word activeLanes)");
        text.add("                { kernel.run(thread, activeLanes); });");
    }

    text.closeBrace();
    text.closeBrace();

    return text;
}

NativeSourceBlock NativeKernelEmitter::describeRegistration() const
{
    auto text = NativeSourceBlock {0};
    auto identity = Strings::formatHex(*registeredIdentity);
    text.declare(name.function + "Registration",
                 {"NativeKernelRegistration",
                  {Strings::format("0x{}ull", identity), name.function},
                  true});
    return text;
}

NativeSourceBlock NativeKernelEmitter::assemble() const
{
    auto file = NativeSourceBlock {0};

    file.add("// Generated from a compute kernel; do not edit.");

    if (registeredIdentity)
        file.add("#include <eacp/GPU/CpuCompute/NativeKernelRegistry.h>");

    file.add("#include <eacp/GPU/CpuCompute/NativeKernelSupport.h>");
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

    if (registeredIdentity)
    {
        file.separate();
        file.append(describeFunction());
        file.separate();
        file.append(describeRegistration());
        file.add("} // namespace");
    }
    else
    {
        file.add("} // namespace");
        file.separate();
        file.append(describeFunction());
    }

    file.add(Strings::format("}} // namespace {}", name.enclosingNamespace));

    return file;
}

NativeKernelSource
    emitPlannedKernel(const ShaderGraph& graph,
                      const Plan& plan,
                      const NativeKernelName& name,
                      std::optional<std::uint64_t> identityToRegister = {})
{
    if (graph.functionCount() > 0 || graph.usesRayQueries())
        return {{}, "the native kernel generator does not support a function call"};

    auto emit = [&](const Vector<KernelPassItem>& passItems)
    {
        return NativeKernelEmitter {graph, plan, name, identityToRegister, passItems}
            .emit();
    };

    auto options = KernelPassOptions {};
    options.isBlockCall = [&](int id)
    { return findMathCall(graph, plan, id).has_value(); };

    // Splitting the loops as well can keep too many values.
    for (auto splitsLoops: {true, false})
    {
        options.splitsLoops = splitsLoops;

        if (auto items = scheduleKernelPasses(graph, plan, options); !items.empty())
            if (auto inPasses = emit(items); inPasses.isValid())
                return inPasses;
    }

    return emit({});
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

NativeKernelSource emitRegisteredNativeKernel(const ShaderGraph& graph)
{
    auto plan = Plan {graph};
    auto identity = identifyNativeKernel(graph, plan);
    auto name = getIdentityName(identity.value_or(0));
    return emitPlannedKernel(graph, plan, name, identity);
}
} // namespace eacp::GPU::CpuCompute
