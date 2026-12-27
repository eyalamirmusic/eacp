#include "Helpers.h"
#include "Interpreter.h"
#include "SimdMath.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace eacp::GPU::CpuCompute
{
namespace
{
using Lanes::toFloat;
using Lanes::toSigned;
using Lanes::toWord;

template <typename Function>
void builtinMap(const Context& context, const Plan::Node& node, Function function)
{
    for (auto component = 0; component < node.components; ++component)
        Lanes::mapFloats(context.lanes(node, component),
                         context.operand(node, 0, component),
                         context.computedLanes,
                         function);
}

template <typename Function>
void builtinWords(const Context& context, const Plan::Node& node, Function function)
{
    for (auto component = 0; component < node.components; ++component)
        Lanes::mapWords(context.lanes(node, component),
                        context.operand(node, 0, component),
                        context.computedLanes,
                        function);
}

using BuiltinRowFunction = void (*)(Word*, const Word*, int);

void builtinMapRows(const Context& context,
                    const Plan::Node& node,
                    BuiltinRowFunction function)
{
    for (auto component = 0; component < node.components; ++component)
        function(context.lanes(node, component),
                 context.operand(node, 0, component),
                 context.computedLanes);
}

using BuiltinRowPairFunction = void (*)(Word*, const Word*, const Word*, int);

void builtinZipRows(const Context& context,
                    const Plan::Node& node,
                    BuiltinRowPairFunction function)
{
    for (auto component = 0; component < node.components; ++component)
        function(context.lanes(node, component),
                 context.operand(node, 0, component),
                 context.operand(node, 1, component),
                 context.computedLanes);
}

void builtinZip3Rows(const Context& context,
                     const Plan::Node& node,
                     LaneKernels::Zip3 kernel)
{
    for (auto component = 0; component < node.components; ++component)
        kernel(context.lanes(node, component),
               context.operand(node, 0, component),
               context.operand(node, 1, component),
               context.operand(node, 2, component),
               context.computedLanes);
}

void builtinUnaryMath(const Context& context, const Plan::Node& node)
{
    switch ((MathFunction) node.sub)
    {
        case MathFunction::Sin:
            builtinMapRows(context, node, SimdMath::sin);
            return;
        case MathFunction::Cos:
            builtinMapRows(context, node, SimdMath::cos);
            return;
        case MathFunction::Tan:
            builtinMapRows(context, node, SimdMath::tan);
            return;
        case MathFunction::Asin:
            builtinMap(context, node, [](float x) { return std::asin(x); });
            return;
        case MathFunction::Acos:
            builtinMap(context, node, [](float x) { return std::acos(x); });
            return;
        case MathFunction::Atan:
            builtinMapRows(context, node, SimdMath::atan);
            return;
        case MathFunction::Sinh:
            builtinMap(context, node, [](float x) { return std::sinh(x); });
            return;
        case MathFunction::Cosh:
            builtinMap(context, node, [](float x) { return std::cosh(x); });
            return;
        case MathFunction::Tanh:
            builtinMapRows(context, node, SimdMath::tanh);
            return;
        case MathFunction::Asinh:
            builtinMap(context, node, [](float x) { return std::asinh(x); });
            return;
        case MathFunction::Acosh:
            builtinMap(context, node, [](float x) { return std::acosh(x); });
            return;
        case MathFunction::Atanh:
            builtinMap(context, node, [](float x) { return std::atanh(x); });
            return;
        case MathFunction::Exp:
            builtinMapRows(context, node, SimdMath::exp);
            return;
        case MathFunction::Exp2:
            builtinMapRows(context, node, SimdMath::exp2);
            return;
        case MathFunction::Log:
            builtinMapRows(context, node, SimdMath::log);
            return;
        case MathFunction::Log2:
            builtinMapRows(context, node, SimdMath::log2);
            return;
        case MathFunction::Log10:
            builtinMapRows(context, node, SimdMath::log10);
            return;
        case MathFunction::Sqrt:
            builtinMapRows(context, node, context.kernels.sqrt);
            return;
        case MathFunction::Rsqrt:
            builtinMapRows(context, node, context.kernels.reciprocalSqrt);
            return;
        case MathFunction::Floor:
            builtinMapRows(context, node, context.kernels.floor);
            return;
        case MathFunction::Ceil:
            builtinMapRows(context, node, context.kernels.ceil);
            return;
        case MathFunction::Trunc:
            builtinMapRows(context, node, context.kernels.trunc);
            return;
        case MathFunction::Round:
            builtinMapRows(context, node, context.kernels.round);
            return;
        case MathFunction::Fract:
            builtinMapRows(context, node, context.kernels.fract);
            return;
        case MathFunction::Sign:
            builtinMapRows(context, node, context.kernels.signF);
            return;
        case MathFunction::Abs:
            builtinMapRows(context, node, context.kernels.absF);
            return;
    }
}

struct VectorLanes
{
    const Word* component[4] = {};
};

VectorLanes builtinVector(const Context& context,
                          const Plan::Node& node,
                          int which,
                          int width)
{
    auto vector = VectorLanes {};

    for (auto component = 0; component < width; ++component)
        vector.component[component] = context.operand(node, which, component);

    return vector;
}

struct OutputLanes
{
    Word* component[4] = {};
};

OutputLanes builtinOutput(const Context& context, const Plan::Node& node, int width)
{
    auto output = OutputLanes {};

    for (auto component = 0; component < width; ++component)
        output.component[component] = context.lanes(node, component);

    return output;
}

void builtinDot(
    Word* out, const VectorLanes& a, const VectorLanes& b, int width, int count)
{
    for (auto component = 0; component < width; ++component)
        Lanes::accumulateProduct(
            out, a.component[component], b.component[component], component, count);
}

void builtinSquaredDistance(
    Word* out, const VectorLanes& a, const VectorLanes& b, int width, int count)
{
    const auto& kernels = laneKernels();

    kernels.subtractF(out, a.component[0], b.component[0], count);
    kernels.multiplyF(out, out, out, count);

    for (auto component = 1; component < width; ++component)
        kernels.addSquaredDifference(
            out, a.component[component], b.component[component], count);
}

void builtinCopyFirstRow(const OutputLanes& out, int width, int count)
{
    for (auto component = 1; component < width; ++component)
        Lanes::copy(out.component[component], out.component[0], count);
}

void builtinCrossRow(Word* out,
                     const VectorLanes& a,
                     const VectorLanes& b,
                     int first,
                     int second,
                     int count)
{
    const auto& kernels = laneKernels();
    kernels.multiplyF(out, a.component[first], b.component[second], count);
    kernels.subtractProduct(out, a.component[second], b.component[first], count);
}

void builtinGeometric(const Context& context, const Plan::Node& node)
{
    auto width = static_cast<int>(node.order);
    auto count = context.computedLanes;
    auto a = builtinVector(context, node, 0, width);

    switch (node.op)
    {
        case Op::Dot:
        {
            auto b = builtinVector(context, node, 1, width);
            builtinDot(context.lanes(node, 0), a, b, width, count);
            return;
        }

        case Op::Length:
        {
            auto* out = context.lanes(node, 0);
            builtinDot(out, a, a, width, count);
            context.kernels.sqrt(out, out, count);
            return;
        }

        case Op::Distance:
        {
            auto b = builtinVector(context, node, 1, width);
            auto* out = context.lanes(node, 0);
            builtinSquaredDistance(out, a, b, width, count);
            context.kernels.sqrt(out, out, count);
            return;
        }

        case Op::Normalize:
        {
            auto out = builtinOutput(context, node, width);
            builtinDot(out.component[0], a, a, width, count);
            context.kernels.reciprocalSqrt(
                out.component[0], out.component[0], count);
            builtinCopyFirstRow(out, width, count);

            for (auto component = 0; component < width; ++component)
                context.kernels.multiplyF(out.component[component],
                                          a.component[component],
                                          out.component[component],
                                          count);

            return;
        }

        case Op::Cross:
        {
            auto b = builtinVector(context, node, 1, 3);
            auto out = builtinOutput(context, node, 3);
            builtinCrossRow(out.component[0], a, b, 1, 2, count);
            builtinCrossRow(out.component[1], a, b, 2, 0, count);
            builtinCrossRow(out.component[2], a, b, 0, 1, count);
            return;
        }

        case Op::Reflect:
        {
            auto normal = builtinVector(context, node, 1, width);
            auto out = builtinOutput(context, node, width);
            builtinDot(out.component[0], normal, a, width, count);
            builtinCopyFirstRow(out, width, count);

            for (auto component = 0; component < width; ++component)
                Lanes::updateFloats(out.component[component],
                                    a.component[component],
                                    normal.component[component],
                                    count,
                                    [](float cosine, float incident, float n)
                                    { return incident - 2.f * cosine * n; });

            return;
        }

        case Op::Refract:
        {
            auto normal = builtinVector(context, node, 1, width);
            const auto* etas = context.operand(node, 2, 0);
            auto out = builtinOutput(context, node, width);
            builtinDot(out.component[0], normal, a, width, count);
            builtinCopyFirstRow(out, width, count);

            auto refract = [](float cosine, float incident, float n, float eta)
            {
                auto k = 1.f - eta * eta * (1.f - cosine * cosine);
                auto refracted = eta * incident - (eta * cosine + std::sqrt(k)) * n;
                return toFloat(toWord(refracted) & ~Lanes::maskOf(k < 0.f));
            };

            for (auto component = 0; component < width; ++component)
                Lanes::updateFloats(out.component[component],
                                    a.component[component],
                                    normal.component[component],
                                    etas,
                                    count,
                                    refract);

            return;
        }

        case Op::FaceForward:
        {
            auto incident = builtinVector(context, node, 1, width);
            auto reference = builtinVector(context, node, 2, width);
            auto out = builtinOutput(context, node, width);
            builtinDot(out.component[0], reference, incident, width, count);
            builtinCopyFirstRow(out, width, count);

            for (auto component = 0; component < width; ++component)
                Lanes::updateFloats(out.component[component],
                                    a.component[component],
                                    count,
                                    [](float cosine, float n)
                                    { return cosine < 0.f ? n : -n; });

            return;
        }

        default:
            return;
    }
}

void builtinTranspose(const Context& context, const Plan::Node& node)
{
    auto columns = static_cast<int>(node.columns);
    auto rows = static_cast<int>(node.rows);

    for (auto column = 0; column < rows; ++column)
        for (auto row = 0; row < columns; ++row)
            Lanes::copy(context.lanes(node, column * columns + row),
                        context.operand(node, 0, row * rows + column),
                        context.computedLanes);
}

struct MatrixLanes
{
    const Word* element[16] = {};
    int order = 0;

    float at(int column, int row, int lane) const
    {
        return toFloat(element[column * order + row][lane]);
    }
};

float builtinDeterminant2(float a, float b, float c, float d)
{
    return a * d - c * b;
}

float builtinDeterminant3(const float m[9])
{
    auto first = m[0] * builtinDeterminant2(m[4], m[5], m[7], m[8]);
    auto second = m[3] * builtinDeterminant2(m[1], m[2], m[7], m[8]);
    auto third = m[6] * builtinDeterminant2(m[1], m[2], m[4], m[5]);
    return first - second + third;
}

float builtinDeterminantAt(const MatrixLanes& matrix, int lane)
{
    auto order = matrix.order;

    if (order == 2)
        return builtinDeterminant2(matrix.at(0, 0, lane),
                                   matrix.at(0, 1, lane),
                                   matrix.at(1, 0, lane),
                                   matrix.at(1, 1, lane));

    if (order == 3)
    {
        float m[9];

        for (auto index = 0; index < 9; ++index)
            m[index] = matrix.at(index / 3, index % 3, lane);

        return builtinDeterminant3(m);
    }

    auto sum = 0.f;

    for (auto column = 0; column < 4; ++column)
    {
        float minor[9];
        auto written = 0;

        for (auto other = 0; other < 4; ++other)
        {
            if (other == column)
                continue;

            for (auto row = 1; row < 4; ++row)
                minor[written++] = matrix.at(other, row, lane);
        }

        auto term = matrix.at(column, 0, lane) * builtinDeterminant3(minor);
        sum = column == 0 ? term : (column % 2 == 0 ? sum + term : sum - term);
    }

    return sum;
}

void builtinDeterminant(const Context& context, const Plan::Node& node)
{
    auto matrix = MatrixLanes {};
    matrix.order = node.order;

    for (auto index = 0; index < matrix.order * matrix.order; ++index)
        matrix.element[index] = context.operand(node, 0, index);

    auto* out = context.lanes(node, 0);
    auto count = context.computedLanes;

    for (auto lane = 0; lane < count; ++lane)
        out[lane] = toWord(builtinDeterminantAt(matrix, lane));
}

template <typename Function>
void builtinUnpack(const Context& context, const Plan::Node& node, Function function)
{
    auto width = static_cast<int>(node.components);
    auto out = builtinOutput(context, node, width);
    const auto* bits = context.operand(node, 0, 0);
    auto count = context.computedLanes;

    for (auto lane = 0; lane < count; ++lane)
    {
        auto values = function(bits[lane]);

        for (auto component = 0; component < width; ++component)
            out.component[component][lane] = toWord(values[component]);
    }
}

template <typename Function>
void builtinRead(const Context& context, const Plan::Node& node, Function function)
{
    Lanes::zipWords(context.lanes(node, 0),
                    context.operand(node, 0, 0),
                    context.operand(node, 1, 0),
                    context.computedLanes,
                    [function](Word bits, Word position)
                    { return toWord(function(bits, position)); });
}

template <typename Function>
void builtinPackFloat2(const Context& context,
                       const Plan::Node& node,
                       Function function)
{
    auto values = builtinVector(context, node, 0, 2);
    auto* out = context.lanes(node, 0);
    auto count = context.computedLanes;

    for (auto lane = 0; lane < count; ++lane)
        out[lane] = function(HelperFloat2 {toFloat(values.component[0][lane]),
                                           toFloat(values.component[1][lane])});
}

template <typename Function>
void builtinPackFloat4(const Context& context,
                       const Plan::Node& node,
                       Function function)
{
    auto values = builtinVector(context, node, 0, 4);
    auto* out = context.lanes(node, 0);
    auto count = context.computedLanes;

    for (auto lane = 0; lane < count; ++lane)
        out[lane] = function(HelperFloat4 {toFloat(values.component[0][lane]),
                                           toFloat(values.component[1][lane]),
                                           toFloat(values.component[2][lane]),
                                           toFloat(values.component[3][lane])});
}

void builtinReadHalf(const Context& context, const Plan::Node& node)
{
    auto* out = context.lanes(node, 0);
    auto count = context.computedLanes;

    Lanes::zipWords(out,
                    context.operand(node, 0, 0),
                    context.operand(node, 1, 0),
                    count,
                    [](Word bits, Word parity)
                    { return bits >> (16u * (parity & 1u)); });
    widenHalves(out, count);
}

void builtinUnpackHalf2(const Context& context, const Plan::Node& node)
{
    auto out = builtinOutput(context, node, 2);
    const auto* bits = context.operand(node, 0, 0);
    auto count = context.computedLanes;

    Lanes::copy(out.component[0], bits, count);
    Lanes::mapWords(
        out.component[1], bits, count, [](Word word) { return word >> 16u; });

    for (auto* row: {out.component[0], out.component[1]})
        widenHalves(row, count);
}

void builtinPackHalf2(const Context& context, const Plan::Node& node)
{
    constexpr auto chunkLanes = 64;
    auto low = std::array<std::uint16_t, chunkLanes> {};
    auto high = low;

    auto values = builtinVector(context, node, 0, 2);
    auto* out = context.lanes(node, 0);
    auto count = context.computedLanes;

    for (auto begin = 0; begin < count; begin += chunkLanes)
    {
        auto lanes = std::min(chunkLanes, count - begin);
        narrowToHalves(low.data(), values.component[0] + begin, lanes);
        narrowToHalves(high.data(), values.component[1] + begin, lanes);

        for (auto lane = 0; lane < lanes; ++lane)
        {
            auto at = static_cast<std::size_t>(lane);
            out[begin + lane] = Word {low[at]} | (Word {high[at]} << 16u);
        }
    }
}

void builtinRoundToHalfRow(Word* out, const Word* in, int count)
{
    Lanes::copy(out, in, count);
    roundToHalves(out, count);
}

std::uint32_t builtinFirstLeadingBitSigned(Word value)
{
    return Lanes::fromSigned(firstLeadingBit(toSigned(value)));
}

std::uint32_t builtinFirstLeadingBitUnsigned(Word value)
{
    return firstLeadingBit(value);
}

std::uint32_t builtinExtractBitsSigned(Word value, Word offset, Word count)
{
    return Lanes::fromSigned(extractBits(toSigned(value), offset, count));
}

std::uint32_t builtinExtractBitsUnsigned(Word value, Word offset, Word count)
{
    return extractBits(value, offset, count);
}

template <typename Function>
void builtinExtractField(const Context& context,
                         const Plan::Node& node,
                         Function function)
{
    const auto* offsets = context.operand(node, 1, 0);
    const auto* counts = context.operand(node, 2, 0);
    auto count = context.computedLanes;

    for (auto component = 0; component < node.components; ++component)
    {
        auto* out = context.lanes(node, component);
        const auto* values = context.operand(node, 0, component);

        for (auto lane = 0; lane < count; ++lane)
            out[lane] = function(values[lane], offsets[lane], counts[lane]);
    }
}

void builtinInsertField(const Context& context, const Plan::Node& node)
{
    const auto* offsets = context.operand(node, 2, 0);
    const auto* counts = context.operand(node, 3, 0);
    auto count = context.computedLanes;

    for (auto component = 0; component < node.components; ++component)
    {
        auto* out = context.lanes(node, component);
        const auto* values = context.operand(node, 0, component);
        const auto* newBits = context.operand(node, 1, component);

        for (auto lane = 0; lane < count; ++lane)
            out[lane] =
                insertBits(values[lane], newBits[lane], offsets[lane], counts[lane]);
    }
}

void builtinPackInt8x4(const Context& context, const Plan::Node& node)
{
    auto values = builtinVector(context, node, 0, 4);
    auto* out = context.lanes(node, 0);
    auto count = context.computedLanes;

    for (auto lane = 0; lane < count; ++lane)
        out[lane] = packInt8x4(HelperInt4 {toSigned(values.component[0][lane]),
                                           toSigned(values.component[1][lane]),
                                           toSigned(values.component[2][lane]),
                                           toSigned(values.component[3][lane])});
}

void builtinPackUInt8x4(const Context& context, const Plan::Node& node)
{
    auto values = builtinVector(context, node, 0, 4);
    auto* out = context.lanes(node, 0);
    auto count = context.computedLanes;

    for (auto lane = 0; lane < count; ++lane)
        out[lane] = packUInt8x4(HelperUInt4 {values.component[0][lane],
                                             values.component[1][lane],
                                             values.component[2][lane],
                                             values.component[3][lane]});
}

void builtinHelper(const Context& context, const Plan::Node& node)
{
    switch ((HelperFunction) node.sub)
    {
        case HelperFunction::Erf:
            builtinMap(context, node, errorFunction);
            return;
        case HelperFunction::Erfc:
            builtinMap(context, node, complementaryErrorFunction);
            return;
        case HelperFunction::SaturatingTanh:
            builtinMapRows(context, node, SimdMath::tanh);
            return;
        case HelperFunction::UnpackHalf2:
            builtinUnpackHalf2(context, node);
            return;
        case HelperFunction::PackHalf2:
            builtinPackHalf2(context, node);
            return;
        case HelperFunction::ReadHalf:
            builtinReadHalf(context, node);
            return;
        case HelperFunction::UnpackBFloat16x2:
            builtinUnpack(context, node, unpackBFloat16x2);
            return;
        case HelperFunction::PackBFloat16x2:
            builtinPackFloat2(context, node, packBFloat16x2);
            return;
        case HelperFunction::ReadBFloat16:
            builtinRead(context, node, readBFloat16);
            return;
        case HelperFunction::ReadInt8:
            builtinRead(context, node, readInt8);
            return;
        case HelperFunction::ReadUInt8:
            builtinRead(context, node, readUInt8);
            return;
        case HelperFunction::UnpackInt8x4:
            builtinUnpack(context, node, unpackInt8x4);
            return;
        case HelperFunction::UnpackUInt8x4:
            builtinUnpack(context, node, unpackUInt8x4);
            return;
        case HelperFunction::UnpackInt4x4:
            builtinUnpack(context, node, unpackInt4x4);
            return;
        case HelperFunction::UnpackUInt4x4:
            builtinUnpack(context, node, unpackUInt4x4);
            return;
        case HelperFunction::PackInt8x4:
            builtinPackInt8x4(context, node);
            return;
        case HelperFunction::PackUInt8x4:
            builtinPackUInt8x4(context, node);
            return;
        case HelperFunction::QuantizeToF16:
            builtinMapRows(context, node, builtinRoundToHalfRow);
            return;
        case HelperFunction::PackUnorm8x4:
            builtinPackFloat4(context, node, packUnorm8x4);
            return;
        case HelperFunction::PackSnorm8x4:
            builtinPackFloat4(context, node, packSnorm8x4);
            return;
        case HelperFunction::PackUnorm16x2:
            builtinPackFloat2(context, node, packUnorm16x2);
            return;
        case HelperFunction::PackSnorm16x2:
            builtinPackFloat2(context, node, packSnorm16x2);
            return;
        case HelperFunction::UnpackUnorm8x4:
            builtinUnpack(context, node, unpackUnorm8x4);
            return;
        case HelperFunction::UnpackSnorm8x4:
            builtinUnpack(context, node, unpackSnorm8x4);
            return;
        case HelperFunction::UnpackUnorm16x2:
            builtinUnpack(context, node, unpackUnorm16x2);
            return;
        case HelperFunction::UnpackSnorm16x2:
            builtinUnpack(context, node, unpackSnorm16x2);
            return;
        case HelperFunction::CountOneBits:
            builtinWords(context, node, countOneBits);
            return;
        case HelperFunction::ReverseBits:
            builtinWords(context, node, reverseBits);
            return;
        case HelperFunction::CountLeadingZeros:
            builtinWords(context, node, countLeadingZeros);
            return;
        case HelperFunction::CountTrailingZeros:
            builtinWords(context, node, countTrailingZeros);
            return;
        case HelperFunction::FirstLeadingBitUnsigned:
            builtinWords(context, node, builtinFirstLeadingBitUnsigned);
            return;
        case HelperFunction::FirstLeadingBitSigned:
            builtinWords(context, node, builtinFirstLeadingBitSigned);
            return;
        case HelperFunction::FirstTrailingBit:
            builtinWords(context, node, firstTrailingBit);
            return;
        case HelperFunction::ExtractBitsUnsigned:
            builtinExtractField(context, node, builtinExtractBitsUnsigned);
            return;
        case HelperFunction::ExtractBitsSigned:
            builtinExtractField(context, node, builtinExtractBitsSigned);
            return;
        case HelperFunction::InsertBits:
            builtinInsertField(context, node);
            return;
    }
}

void builtinReduceMask(const Context& context, const Plan::Node& node, bool all)
{
    auto* out = context.lanes(node, 0);
    auto count = context.computedLanes;
    Lanes::copy(out, context.operand(node, 0, 0), count);

    for (auto component = 1; component < static_cast<int>(node.order); ++component)
    {
        const auto* mask = context.operand(node, 0, component);

        for (auto lane = 0; lane < count; ++lane)
            out[lane] = all ? out[lane] & mask[lane] : out[lane] | mask[lane];
    }
}
} // namespace

void evaluateCall(const Context& context, const Plan::Node& node)
{
    switch (node.op)
    {
        case Op::UnaryMath:
            builtinUnaryMath(context, node);
            return;

        case Op::CopyBits:
            for (auto component = 0; component < node.components; ++component)
                Lanes::copy(context.lanes(node, component),
                            context.operand(node, 0, component),
                            context.computedLanes);
            return;

        case Op::AbsS:
            builtinMapRows(context, node, context.kernels.absS);
            return;

        case Op::MinF:
            builtinZipRows(context, node, context.kernels.minF);
            return;

        case Op::MaxF:
            builtinZipRows(context, node, context.kernels.maxF);
            return;

        case Op::MinU:
            builtinZipRows(context, node, context.kernels.minU);
            return;

        case Op::MaxU:
            builtinZipRows(context, node, context.kernels.maxU);
            return;

        case Op::MinS:
            builtinZipRows(context, node, context.kernels.minS);
            return;

        case Op::MaxS:
            builtinZipRows(context, node, context.kernels.maxS);
            return;

        case Op::Pow:
            builtinZipRows(context, node, SimdMath::pow);
            return;

        case Op::Atan2:
            builtinZipRows(context, node, SimdMath::atan2);
            return;

        case Op::Step:
            builtinZipRows(context, node, context.kernels.step);
            return;

        case Op::Clamp:
            builtinZip3Rows(context, node, context.kernels.clamp);
            return;

        case Op::Mix:
            builtinZip3Rows(context, node, context.kernels.mix);
            return;

        case Op::Smoothstep:
            builtinZip3Rows(context, node, context.kernels.smoothstep);
            return;

        case Op::Fma:
            builtinZip3Rows(context, node, context.kernels.fusedMultiplyAdd);
            return;

        case Op::Dot:
        case Op::Length:
        case Op::Distance:
        case Op::Cross:
        case Op::Normalize:
        case Op::Reflect:
        case Op::Refract:
        case Op::FaceForward:
            builtinGeometric(context, node);
            return;

        case Op::Transpose:
            builtinTranspose(context, node);
            return;

        case Op::Determinant:
            builtinDeterminant(context, node);
            return;

        case Op::All:
            builtinReduceMask(context, node, true);
            return;

        case Op::Any:
            builtinReduceMask(context, node, false);
            return;

        case Op::FloatFromU:
            builtinMapRows(context, node, context.kernels.floatFromU);
            return;

        case Op::FloatFromS:
            builtinMapRows(context, node, context.kernels.floatFromS);
            return;

        case Op::FloatFromMask:
            builtinMapRows(context, node, context.kernels.floatFromMask);
            return;

        case Op::IntFromF:
            builtinMapRows(context, node, context.kernels.intFromF);
            return;

        case Op::UIntFromF:
            builtinMapRows(context, node, context.kernels.uintFromF);
            return;

        case Op::IntFromMask:
            builtinWords(context, node, [](Word a) { return a & 1u; });
            return;

        case Op::Helper:
            builtinHelper(context, node);
            return;

        default:
            return;
    }
}
} // namespace eacp::GPU::CpuCompute
