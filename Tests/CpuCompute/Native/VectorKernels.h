#pragma once

#include <eacp/GPU/Codegen/ComputeKernel.h>

namespace CpuComputeTests
{
using namespace eacp::GPU;

template <int Width>
auto makeFloatVector(const Float& x, const Float& y, const Float& z, const Float& w)
{
    if constexpr (Width == 2)
        return float2(x, y);
    else if constexpr (Width == 3)
        return float3(x, y, z);
    else
        return float4(x, y, z, w);
}

// The operands of an operation, and a third vector and a scalar for those with
// more than two. Every pair of first and second is in some component.
template <int Width>
struct VectorOperands
{
    VectorOperands(const Uniform<InputBuffer>& first,
                   const Uniform<InputBuffer>& second,
                   const UInt& i)
        : c(second[i + 5u])
        , a(makeFloatVector<Width>(first[i], second[i], c, first[i + 70u]))
        , b(makeFloatVector<Width>(second[i], c, first[i], second[i + 9u]))
        , d(makeFloatVector<Width>(c, first[i], second[i], c))
    {
    }

    using FloatVector =
        decltype(makeFloatVector<Width>(Float {}, Float {}, Float {}, Float {}));

    Float c;
    FloatVector a;
    FloatVector b;
    FloatVector d;
};

// `results` vectors a thread in each output, one for each operation.
template <int Width>
struct VectorArithmeticKernel final : ComputeKernel
{
    static constexpr auto results = 20;

    VectorArithmeticKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto operands = VectorOperands<Width> {first, second, i};
        const auto& [c, a, b, d] = operands;

        auto next = 0u;
        auto put = [&](const auto& value)
        { write(arithmetic, i * (unsigned) results + next++, value); };

        put(a + b);
        put(a - b);
        put(a * b);
        put(a / b);
        put(a * c);
        put(c - a);
        put(gain / a);
        put(min(a, b));
        put(max(a, gain));
        put(clamp(a, b, d));
        put(clamp(a, -1.0f, gain));
        put(mix(a, b, d));
        put(mix(a, b, c));
        put(fma(a, b, d));
        put(fma(a, gain, b));
        put(smoothstep(a, b, d));
        put(smoothstep(-1.0f, gain, a));
        put(fract(a));
        put(a * makeFloatVector<Width>(sin(gain), gain, exp(gain), c));
        put(sin(makeFloatVector<Width>(gain, gain * 2.0f, gain, gain)) + b);

        next = 0u;
        auto putExact = [&](const auto& value)
        { write(exact, i * (unsigned) results + next++, value); };

        putExact(-a);
        putExact(step(a, b));
        putExact(step(gain, a));
        putExact(select(first[i] < c, a, b));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> arithmetic;
    Uniform<OutputBuffer> exact;
    Uniform<Float> gain;
    EACP_SHADER(first, second, arithmetic, exact, gain)
};

template <int Width>
struct VectorMathKernel final : ComputeKernel
{
    static constexpr auto results = 21;

    VectorMathKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto operands = VectorOperands<Width> {first, second, i};
        const auto& a = operands.a;

        auto next = 0u;
        auto put = [&](const auto& value)
        { write(output, i * (unsigned) results + next++, value); };

        put(abs(a));
        put(floor(a));
        put(ceil(a));
        put(trunc(a));
        put(round(a));
        put(sign(a));
        put(sqrt(a));
        put(rsqrt(a));
        put(sin(a));
        put(cos(a));
        put(tan(a));
        put(atan(a));
        put(tanh(a));
        put(saturatingTanh(a));
        put(exp(a));
        put(exp2(a));
        put(log(a));
        put(log2(a));
        put(log10(a));
        put(pow(a, operands.b));
        put(atan2(a, operands.c));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> output;
    EACP_SHADER(first, second, output)
};

template <int Width>
struct VectorIntegerKernel final : ComputeKernel
{
    static constexpr auto results = 25;

    VectorIntegerKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto operands = VectorOperands<Width> {first, second, i};
        auto a = asUInt(operands.a);
        auto b = asUInt(operands.b);
        auto c = asUInt(operands.c);
        auto p = toInt(a);
        auto q = toInt(b);

        auto next = 0u;
        auto put = [&](const auto& value)
        { write(integers, i * (unsigned) results + next++, value); };

        put(toInt(a + b));
        put(toInt(a - b * 3u));
        put(toInt(c - a));
        put(toInt((a & b) ^ (a | ~b)));
        put(toInt(a << b));
        put(toInt(a >> b));
        put(toInt(a >> 7u));
        put(toInt(a / 7u + b % divisor));
        put(toInt(a / divisor));
        put(toInt(min(a, b)));
        put(toInt(max(a, b)));
        put(toInt(select(c < divisor, a, b)));
        put(p + q);
        put(p * q - 3);
        put(-p);
        put((p & q) ^ (p | ~q));
        put(p << q);
        put(p >> q);
        put(p >> 7);
        put(min(p, q));
        put(max(p, q));
        put(abs(p));
        put(select(c >= divisor, p, q));
        put(toInt(operands.a));
        put(toInt(toUInt(operands.a)));

        next = 0u;
        auto putFloats = [&](const auto& value)
        { write(floats, i * (unsigned) results + next++, value); };

        putFloats(toFloat(a));
        putFloats(toFloat(p));
        putFloats(asFloat(a ^ 0x80000000u));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<IntOutputBuffer> integers;
    Uniform<OutputBuffer> floats;
    Uniform<UInt> divisor;
    EACP_SHADER(first, second, integers, floats, divisor)
};

template <int Width>
struct VectorGeometryKernel final : ComputeKernel
{
    static constexpr auto results = 12;

    VectorGeometryKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto operands = VectorOperands<Width> {first, second, i};
        const auto& [c, a, b, d] = operands;

        auto next = 0u;
        auto putExact = [&](const auto& value)
        { write(exact, i * (unsigned) results + next++, value); };

        // What it computes to turn is not in scope for the values after it.
        ifThen(first[i] < c, [&] { putExact(faceforward(a, b, d)); });
        putExact(faceforward(b, a, d));

        next = 0u;
        auto putScalar = [&](const Float& value)
        { write(scalars, i * (unsigned) results + next++, value); };

        ifThen(c < second[i], [&] { putScalar(length(a)); });
        putScalar(dot(a, b));
        putScalar(length(a));
        putScalar(length(d));
        putScalar(distance(a, b));
        putScalar(distance(b, d));
        putScalar(dot(makeFloatVector<Width>(gain, gain, gain, gain), a));
        putScalar(length(makeFloatVector<Width>(gain, gain * 2.0f, gain, gain)));

        next = 0u;
        auto put = [&](const auto& value)
        { write(vectors, i * (unsigned) results + next++, value); };

        auto unitA = normalize(a);
        auto unitB = normalize(b);

        put(unitA);
        put(normalize(a * 0.0f));
        put(reflect(a, b));
        put(reflect(unitA, unitB));
        put(refract(a, b, c));
        put(refract(unitA, unitB, gain));
        put(refract(unitA, unitB, 1.5f));
        put(refract(unitB, unitA, 0.75f));
        put(faceforward(unitA, unitB, d));

        auto turned = var(a);
        auto step = var(0u);

        loop(step.get() < i % 4u,
             [&]
             {
                 turned = normalize(turned.get());
                 turned = reflect(turned.get(), b) + turned.get();
                 step = step.get() + 1u;
             });

        put(turned.get());

        if constexpr (Width == 3)
        {
            put(cross(a, b));
            put(cross(unitB, unitA.zxy()));
        }
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> scalars;
    Uniform<OutputBuffer> vectors;
    Uniform<OutputBuffer> exact;
    Uniform<Float> gain;
    EACP_SHADER(first, second, scalars, vectors, exact, gain)
};

// Vector variables assigned in some lanes only, and operations on names too long
// for one component to fit a line.
struct VectorLocalsKernel final : ComputeKernel
{
    VectorLocalsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = asUInt(first[i]);
        auto direction = float3(first[i], second[i], gain);

        auto position = var(direction * 0.5f);
        auto velocity = var(float2(second[i], first[i]));
        auto counts = var(uint2(x, i));
        auto steps = var(toInt(uint3(i, x, i)));

        loop(counts.get().y() % 5u != 0u,
             [&]
             {
                 position = position.get() + direction * velocity.get().x();
                 velocity = max(velocity.get(), position.get().zy()) - 1.0f;
                 counts = counts.get() * uint2(i, 1u) + 1u;
                 ifThen(
                     x % 3u == 0u,
                     [&] { steps = steps.get() * 3 - toInt(uint3(x, i, x)); },
                     [&] { position = mix(position.get(), direction, 0.25f); });
             });

        write(positions, i, position.get() + position.get());
        write(velocities, i, velocity.get() / second[i]);
        write(integers, i, steps.get() + toInt(uint3(counts.get(), i)));
        write(smoothed,
              i,
              smoothstep(theLowerEdgeOfTheSmoothedPartOfARange,
                         theUpperEdgeOfTheSmoothedPartOfARange,
                         position.get()));

        ifThen(x % 5u < 3u, [&] { write3(some, i, abs(position.get()) * gain); });
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> positions;
    Uniform<OutputBuffer> velocities;
    Uniform<IntOutputBuffer> integers;
    Uniform<OutputBuffer> smoothed;
    Uniform<OutputBuffer> some;
    Uniform<Float> gain;
    Uniform<Float> theLowerEdgeOfTheSmoothedPartOfARange;
    Uniform<Float> theUpperEdgeOfTheSmoothedPartOfARange;
    EACP_SHADER(first,
                second,
                positions,
                velocities,
                integers,
                smoothed,
                some,
                gain,
                theLowerEdgeOfTheSmoothedPartOfARange,
                theUpperEdgeOfTheSmoothedPartOfARange)
};

// Values of the uniforms alone that part of an earlier such value computes. Each
// pair has operands of its own, so that no other pair computes them first.
struct UniformGeometryKernel final : ComputeKernel
{
    static constexpr auto results = 14;

    UniformGeometryKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto next = 0u;
        auto put = [&](const auto& value)
        { write(output, i * (unsigned) results + next++, value * first[i]); };

        auto measured = float3(gain, other, 1.0f);
        auto measuredLength = length(measured);
        put(measuredLength);
        put(dot(measured, measured));
        put(dot(measured, measured) + length(measured));

        auto scaled = float3(other, gain, 2.0f);
        auto scaledUnit = normalize(scaled);
        put(scaledUnit.x());
        put(dot(scaled, scaled));

        auto inverted = float2(gain, other);
        auto invertedSquare = dot(inverted, inverted);
        auto invertedUnit = normalize(inverted);
        put(invertedUnit.y());
        put(rsqrt(invertedSquare));

        auto mirrored = float3(gain, 3.0f, other);
        auto mirror = float3(other, 0.5f, gain);
        auto reflected = reflect(mirrored, mirror);
        put(reflected.z());
        put(dot(mirror, mirrored));

        auto bent = float4(gain, other, 0.25f, gain);
        auto surface = float4(0.5f, gain, other, 0.25f);
        auto refracted = refract(bent, surface, other);
        put(refracted.w());
        put(dot(surface, bent));

        auto incident = float2(other, 4.0f);
        auto facing = float2(5.0f, gain);
        auto turned = faceforward(measured.xy(), incident, facing);
        put(turned.x() + dot(facing, incident));

        auto position = float3(gain, other, 6.0f);
        auto smoothed = smoothstep(theLowerEdgeOfTheSmoothedPartOfARange,
                                   theUpperEdgeOfTheSmoothedPartOfARange,
                                   position);
        put(smoothed.y());
        put(smoothstep(theLowerEdgeOfTheSmoothedPartOfARange,
                       theUpperEdgeOfTheSmoothedPartOfARange,
                       position.x()));
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> output;
    Uniform<Float> gain;
    Uniform<Float> other;
    Uniform<Float> theLowerEdgeOfTheSmoothedPartOfARange;
    Uniform<Float> theUpperEdgeOfTheSmoothedPartOfARange;
    EACP_SHADER(first,
                second,
                output,
                gain,
                other,
                theLowerEdgeOfTheSmoothedPartOfARange,
                theUpperEdgeOfTheSmoothedPartOfARange)
};
} // namespace CpuComputeTests
