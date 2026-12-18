#include "CpuCrossCheck.h"

#include <bit>
#include <cstdint>
#include <string>

// select() outside the float vocabulary: an index chosen by a comparison, and a
// mask chosen from two others. Both backends print the conditional operator
// rather than a call, so what each family adds is the type its result is named
// with.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::GPU::CrossChecks;

namespace
{
// The larger of two unsigned values, and a literal floor under it, both picked
// by a comparison. Integers, so the answer is exact and there is nothing to
// tolerance.
struct UIntSelectKernel final : ComputeProgram
{
    UIntSelectKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = toUInt(left[i]);
        auto b = toUInt(right[i]);

        write(output, i, toFloat(select(a > b, a, b)));
        write(output, i + gridCount(), toFloat(select(a > b, 100u, b)));
    }

    Uniform<InputBuffer> left;
    Uniform<InputBuffer> right;
    Uniform<OutputBuffer> output;

    EACP_SHADER(left, right, output)
};
// Every family pc-shader's WGSL selects in, on the device: u32 with literal
// and computed sides, i32, bool, u32 and i32 vectors, and a float, each picked
// by a scalar condition that differs between neighbouring threads.
struct EveryFamilySelectKernel final : ComputeProgram
{
    EveryFamilySelectKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto odd = (i & 1u) == 1u;
        auto base = i * 8u;

        auto u = select(odd, i * 3u, 0xfffffff0u);
        auto s = select(i > 5u, toInt(i) - 20, 7);
        auto b = select(odd, i > 10u, true);
        auto u2 = select(odd, uint2(i, i + 1u), uint2(i << 4u, ~i));
        auto i4 = select(i % 3u == 0u,
                         int4(toInt(i), -1, -2, -3),
                         int4(toInt(i) * -1, 4, 5, 6));
        auto f = select(odd, toFloat(i) * 0.5f, -1.f);

        write(output, base, u);
        write(output, base + 1u, toUInt(s));
        write(output, base + 2u, select(b, 1u, 0u));
        write(output, base + 3u, u2.x() ^ u2.y());
        write(output, base + 4u, toUInt(i4.x() + i4.y()));
        write(output, base + 5u, toUInt(i4.z() * i4.w()));
        write(output, base + 6u, asUInt(f));
        write(output, base + 7u, select(u > 100u, u2.y(), 0u));
    }

    Uniform<UIntOutputBuffer> output;

    EACP_SHADER(output)
};

Vector<std::uint32_t> everyFamilyExpected(int count)
{
    auto words = Vector<std::uint32_t> {};

    for (auto id = 0u; id < (unsigned) count; ++id)
    {
        auto odd = (id & 1u) == 1u;
        auto u = odd ? id * 3u : 0xfffffff0u;
        auto s = id > 5u ? (std::int32_t) id - 20 : 7;
        auto b = odd ? id > 10u : true;
        auto u2x = odd ? id : id << 4u;
        auto u2y = odd ? id + 1u : ~id;
        auto third = id % 3u == 0u;
        auto i4x = third ? (std::int32_t) id : -(std::int32_t) id;
        auto i4y = third ? -1 : 4;
        auto i4z = third ? -2 : 5;
        auto i4w = third ? -3 : 6;
        auto f = odd ? (float) id * 0.5f : -1.f;

        words.add(u);
        words.add((std::uint32_t) s);
        words.add(b ? 1u : 0u);
        words.add(u2x ^ u2y);
        words.add((std::uint32_t) (i4x + i4y));
        words.add((std::uint32_t) (i4z * i4w));
        words.add(std::bit_cast<std::uint32_t>(f));
        words.add(u > 100u ? u2y : 0u);
    }

    return words;
}
} // namespace

auto tUIntSelectEmitsAUIntConditional = test("Select/aUIntSelectIsNamedAsAUInt") = []
{
    auto builder = ShaderBuilder {};

    auto output = builder.outputBuffer();
    auto i = builder.threadId();
    auto picked = select(i > 4u, i, 7u);

    builder.write(output, picked, toFloat(picked));

    for (const auto& source: {emitMetal(builder.graph()),
                              emitHlsl(builder.graph()),
                              emitGlsl(builder.graph())})
    {
        check(contains(source, "uint t0 = ((gid > 4u) ? gid : 7u);"));
        check(contains(source, "buffer0[t0] = float(t0);"));
    }

    expectGlslCompiles(builder.graph());
};

auto tIntVectorSelectEmitsAnIntVectorConditional =
    test("Select/anIntVectorSelectIsNamedAsAnIntVector") = []
{
    auto builder = ShaderBuilder {};

    auto output = builder.outputBuffer();
    auto i = builder.threadId();

    auto a = int2(builder.integer(1), builder.integer(2));
    auto b = int2(builder.integer(3), builder.integer(4));
    auto picked = select(i > 0u, a, b);

    builder.write(output, i, toFloat(picked + picked));

    for (const auto& source: {emitMetal(builder.graph()), emitHlsl(builder.graph())})
    {
        check(contains(source, "int2 t1 = ((gid > 0u) ? int2(1, 2) : int2(3, 4));"));
        check(contains(source, "float2 t2 = float2((t1 + t1));"));
    }

    // The same conditional, in the vector spellings GLSL has of both types.
    auto glsl = emitGlsl(builder.graph());
    check(contains(glsl, "ivec2 t1 = ((gid > 0u) ? ivec2(1, 2) : ivec2(3, 4));"));
    check(contains(glsl, "vec2 t2 = vec2((t1 + t1));"));

    expectGlslCompiles(builder.graph());
};

auto tBoolSelectIsNamedAsABool = test("Select/aBoolSelectIsNamedAsABool") = []
{
    auto builder = ShaderBuilder {};

    auto input = builder.inputBuffer();
    auto output = builder.outputBuffer();
    auto i = builder.threadId();

    auto picked = select(i > 0u, input[i] > 1.0f, false);

    builder.write(output, i, toFloat(picked) + toFloat(picked));

    for (const auto& source: {emitMetal(builder.graph()),
                              emitHlsl(builder.graph()),
                              emitGlsl(builder.graph())})
    {
        check(contains(source,
                       "bool t0 = ((gid > 0u) ? (buffer0[gid] > 1.0) : false);"));
        check(contains(source, "buffer1[gid] = (float(t0) + float(t0));"));
    }

    expectGlslCompiles(builder.graph());
};

auto tUIntSelectRunsExactly = test("Select/picksTheUnsignedValueAsked") = []
{
    auto left = Vector<float> {};
    auto right = Vector<float> {};

    for (auto i = 0; i < 64; ++i)
    {
        left.add((float) i);
        right.add((float) (63 - i));
    }

    auto count = left.size();

    auto kernel = UIntSelectKernel {};

    CrossCheck {kernel}
        .input(kernel.left, left)
        .input(kernel.right, right)
        .output(kernel.output, count * 2)
        .run(count,
             [&](const Readback& readback)
             {
                 const auto& result = readback.floats(kernel.output);

                 for (auto i = 0; i < count; ++i)
                 {
                     auto a = (unsigned) i;
                     auto b = (unsigned) (63 - i);

                     check(result[i] == (float) (a > b ? a : b), readback.name());
                     check(result[count + i] == (float) (a > b ? 100u : b),
                           readback.name());
                 }
             });
};

auto tEveryFamilyRunsOnTheDevice = test("Select/everyFamilyPicksTheSameOnEveryBackend") = []
{
    constexpr auto count = 64;
    auto kernel = EveryFamilySelectKernel {};
    auto expected = everyFamilyExpected(count);

    CrossCheck {kernel}
        .output(kernel.output, count * 8, 0xdeadbeefu)
        .agreeing()
        .run(count,
             [&](const Readback& readback)
             { check(readback.uints(kernel.output) == expected, readback.name()); });
};

// WGSL's select takes the false value first and a scalar condition beside a
// vector as it is; the u32 one keeps its literal typed.
auto tWgslSelects = test("Select/wgslSpellsEveryFamilyFalseValueFirst") = []
{
    auto kernel = EveryFamilySelectKernel {};
    auto wgsl = emitWgsl(kernel.graph());

    check(contains(wgsl, "4294967280u"), wgsl);
    check(contains(wgsl, "select(vec2<u32>("), wgsl);
    check(contains(wgsl, "select(vec4<i32>("), wgsl);
    check(!contains(wgsl, " ? "), wgsl);
};
