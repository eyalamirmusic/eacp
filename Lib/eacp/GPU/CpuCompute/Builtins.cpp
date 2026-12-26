#include "Helpers.h"
#include "Interpreter.h"
#include "SimdMath.h"

#include <climits>
#include <cmath>

namespace eacp::GPU::CpuCompute
{
namespace
{
using Lanes::toFloat;
using Lanes::toSigned;
using Lanes::toWord;

float builtinRsqrt(float x)
{
    return 1.f / std::sqrt(x);
}

float builtinFract(float x)
{
    auto result = x - std::floor(x);
    return result >= 1.f ? 0x1.fffffep-1f : result;
}

float builtinSign(float x)
{
    if (x > 0.f)
        return 1.f;

    if (x < 0.f)
        return -1.f;

    return x == x ? x : 0.f;
}

float builtinClamp(float x, float low, float high)
{
    return Lanes::minimum(Lanes::maximum(x, low), high);
}

float builtinSmoothstep(float edge0, float edge1, float x)
{
    auto t = builtinClamp((x - edge0) / (edge1 - edge0), 0.f, 1.f);
    return t * t * (3.f - 2.f * t);
}

float builtinFma(float a, float b, float c)
{
    return std::fma(a, b, c);
}

float builtinValueOrZero(float x, Word mask)
{
    return toFloat(toWord(x) & mask);
}

Word builtinIntFromFloat(float x)
{
    constexpr auto limit = 0x1p31f;
    auto above = Lanes::maskOf(x >= limit);
    auto below = Lanes::maskOf(x < -limit);
    auto inRange = Lanes::maskOf(x >= -limit) & ~above;
    auto truncated = static_cast<std::int32_t>(builtinValueOrZero(x, inRange));

    return Lanes::fromSigned(truncated) | (above & Lanes::fromSigned(INT_MAX))
           | (below & Lanes::fromSigned(INT_MIN));
}

Word builtinUIntFromFloat(float x)
{
    auto above = Lanes::maskOf(x >= 0x1p32f);
    auto inRange = Lanes::maskOf(x > 0.f) & ~above;

    return static_cast<Word>(builtinValueOrZero(x, inRange)) | above;
}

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
void builtinZip(const Context& context, const Plan::Node& node, Function function)
{
    for (auto component = 0; component < node.components; ++component)
        Lanes::zipFloats(context.lanes(node, component),
                         context.operand(node, 0, component),
                         context.operand(node, 1, component),
                         context.computedLanes,
                         function);
}

template <typename Function>
void builtinZip3(const Context& context, const Plan::Node& node, Function function)
{
    for (auto component = 0; component < node.components; ++component)
        Lanes::zipFloats3(context.lanes(node, component),
                          context.operand(node, 0, component),
                          context.operand(node, 1, component),
                          context.operand(node, 2, component),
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

template <typename Function>
void builtinZipWords(const Context& context,
                     const Plan::Node& node,
                     Function function)
{
    for (auto component = 0; component < node.components; ++component)
        Lanes::zipWords(context.lanes(node, component),
                        context.operand(node, 0, component),
                        context.operand(node, 1, component),
                        context.computedLanes,
                        function);
}

template <typename Function>
void builtinZipSigned(const Context& context,
                      const Plan::Node& node,
                      Function function)
{
    for (auto component = 0; component < node.components; ++component)
        Lanes::zipSigned(context.lanes(node, component),
                         context.operand(node, 0, component),
                         context.operand(node, 1, component),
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

void builtinClampRows(const Context& context, const Plan::Node& node)
{
    for (auto component = 0; component < node.components; ++component)
        SimdMath::clamp(context.lanes(node, component),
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
            builtinMap(context, node, [](float x) { return std::sqrt(x); });
            return;
        case MathFunction::Rsqrt:
            builtinMap(context, node, builtinRsqrt);
            return;
        case MathFunction::Floor:
            builtinMap(context, node, [](float x) { return std::floor(x); });
            return;
        case MathFunction::Ceil:
            builtinMap(context, node, [](float x) { return std::ceil(x); });
            return;
        case MathFunction::Trunc:
            builtinMap(context, node, [](float x) { return std::trunc(x); });
            return;
        case MathFunction::Round:
            builtinMap(context, node, [](float x) { return std::round(x); });
            return;
        case MathFunction::Fract:
            builtinMap(context, node, builtinFract);
            return;
        case MathFunction::Sign:
            builtinMap(context, node, builtinSign);
            return;
        case MathFunction::Abs:
            builtinMap(context, node, [](float x) { return std::fabs(x); });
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
    auto squaredDifference = [](float x, float y)
    {
        auto difference = x - y;
        return difference * difference;
    };

    Lanes::zipFloats(out, a.component[0], b.component[0], count, squaredDifference);

    for (auto component = 1; component < width; ++component)
        Lanes::updateFloats(out,
                            a.component[component],
                            b.component[component],
                            count,
                            [&](float sum, float x, float y)
                            { return sum + squaredDifference(x, y); });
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
    Lanes::zipFloats(out,
                     a.component[first],
                     b.component[second],
                     count,
                     [](float x, float y) { return x * y; });
    Lanes::updateFloats(out,
                        a.component[second],
                        b.component[first],
                        count,
                        [](float product, float x, float y)
                        { return product - x * y; });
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
            Lanes::updateFloats(out, count, [](float x) { return std::sqrt(x); });
            return;
        }

        case Op::Distance:
        {
            auto b = builtinVector(context, node, 1, width);
            auto* out = context.lanes(node, 0);
            builtinSquaredDistance(out, a, b, width, count);
            Lanes::updateFloats(out, count, [](float x) { return std::sqrt(x); });
            return;
        }

        case Op::Normalize:
        {
            auto out = builtinOutput(context, node, width);
            builtinDot(out.component[0], a, a, width, count);
            Lanes::updateFloats(out.component[0], count, builtinRsqrt);
            builtinCopyFirstRow(out, width, count);

            for (auto component = 0; component < width; ++component)
                Lanes::updateFloats(out.component[component],
                                    a.component[component],
                                    count,
                                    [](float scale, float x) { return x * scale; });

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
            builtinUnpack(context, node, unpackHalf2);
            return;
        case HelperFunction::PackHalf2:
            builtinPackFloat2(context, node, packHalf2);
            return;
        case HelperFunction::ReadHalf:
            builtinRead(context, node, readHalf);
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
            builtinMap(context, node, quantizeToF16);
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
            builtinWords(context,
                         node,
                         [](Word a) { return toSigned(a) < 0 ? Word {0} - a : a; });
            return;

        case Op::MinF:
            builtinZipRows(context, node, SimdMath::minimum);
            return;

        case Op::MaxF:
            builtinZipRows(context, node, SimdMath::maximum);
            return;

        case Op::MinU:
            builtinZipWords(
                context, node, [](Word a, Word b) { return a < b ? a : b; });
            return;

        case Op::MaxU:
            builtinZipWords(
                context, node, [](Word a, Word b) { return a > b ? a : b; });
            return;

        case Op::MinS:
            builtinZipSigned(context,
                             node,
                             [](std::int32_t a, std::int32_t b)
                             { return a < b ? a : b; });
            return;

        case Op::MaxS:
            builtinZipSigned(context,
                             node,
                             [](std::int32_t a, std::int32_t b)
                             { return a > b ? a : b; });
            return;

        case Op::Pow:
            builtinZipRows(context, node, SimdMath::pow);
            return;

        case Op::Atan2:
            builtinZipRows(context, node, SimdMath::atan2);
            return;

        case Op::Step:
            builtinZip(context,
                       node,
                       [](float edge, float x) { return x < edge ? 0.f : 1.f; });
            return;

        case Op::Clamp:
            builtinClampRows(context, node);
            return;

        case Op::Mix:
            builtinZip3(context,
                        node,
                        [](float a, float b, float t) { return a + (b - a) * t; });
            return;

        case Op::Smoothstep:
            builtinZip3(context, node, builtinSmoothstep);
            return;

        case Op::Fma:
            builtinZip3(context, node, builtinFma);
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
            builtinWords(
                context, node, [](Word a) { return toWord(static_cast<float>(a)); });
            return;

        case Op::FloatFromS:
            builtinWords(context,
                         node,
                         [](Word a)
                         { return toWord(static_cast<float>(toSigned(a))); });
            return;

        case Op::FloatFromMask:
            builtinWords(
                context, node, [](Word a) { return toWord(a != 0 ? 1.f : 0.f); });
            return;

        case Op::IntFromF:
            builtinWords(context,
                         node,
                         [](Word a) { return builtinIntFromFloat(toFloat(a)); });
            return;

        case Op::UIntFromF:
            builtinWords(context,
                         node,
                         [](Word a) { return builtinUIntFromFloat(toFloat(a)); });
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
