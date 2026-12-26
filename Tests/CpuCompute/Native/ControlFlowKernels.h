#pragma once

#include <eacp/GPU/Codegen/ComputeKernel.h>

namespace CpuComputeTests
{
using namespace eacp::GPU;

// Few of the lanes run each output's store, and one output is stored to on both
// sides of its branch.
struct BranchingKernel final : ComputeKernel
{
    BranchingKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto a = first[i];
        auto x = asUInt(a);
        auto y = asUInt(second[i]);

        ifThen(a < limit, [&] { write(some, i, a * 2.0f); });

        auto chosen = var(0.0f);
        ifThen(
            x % 3u == 0u,
            [&] { chosen = second[i]; },
            [&]
            {
                chosen = a + 1.0f;

                ifThen(
                    y % 2u == 0u,
                    [&]
                    {
                        chosen += 1.0f;
                        ifThen(y % 4u == 0u, [&] { write(nested, i, y); });
                    },
                    [&] { write(nested, i, x); });
            });
        write(either, i, chosen.get());

        auto isOdd = var(x % 2u == 1u);
        auto passes = var(1u);
        ifThen(
            isOdd.get(),
            [&]
            {
                isOdd = false;
                passes += 1u;
            },
            [&] { passes += 10u; });
        write(once, i, select(isOdd.get(), 100u, passes.get()));

        ifThen(
            mode == 1u,
            [&] { write(uniform, i, x + 1u); },
            [&]
            {
                ifThen(y > x, [&] { write(uniform, i, y); });
                ifThen(mode < 3u, [] {}, [&] { write(uniform, i, 3u); });
            });
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> some;
    Uniform<OutputBuffer> either;
    Uniform<UIntOutputBuffer> nested;
    Uniform<UIntOutputBuffer> once;
    Uniform<UIntOutputBuffer> uniform;
    Uniform<Float> limit;
    Uniform<UInt> mode;
    EACP_SHADER(first, second, some, either, nested, once, uniform, limit, mode)
};

// Every loop's length differs between lanes, and is zero in some.
struct LoopingKernel final : ComputeKernel
{
    LoopingKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = asUInt(first[i]);
        auto y = asUInt(second[i]);

        auto step = var(0u);
        auto total = var(x);
        loop(step.get() < x % 17u,
             [&]
             {
                 total = total.get() * 3u + step.get();
                 step += 1u;
             });
        write(simple, i, total.get());

        auto row = var(0);
        auto cells = var(0);
        loop(row.get() < toInt(y % 5u),
             [&]
             {
                 auto column = var(row.get());
                 loop(column.get() < toInt(x % 7u),
                      [&]
                      {
                          cells += column.get() * 10 + row.get();
                          column += 1;
                      });
                 row += 1;
                 ifThen(row.get() == 2, [&] { write(partial, i, cells.get()); });
             });
        write(nested, i, cells.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<UIntOutputBuffer> simple;
    Uniform<IntOutputBuffer> nested;
    Uniform<IntOutputBuffer> partial;
    EACP_SHADER(first, second, simple, nested, partial)
};

struct JumpingKernel final : ComputeKernel
{
    JumpingKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = asUInt(first[i]);
        auto y = asUInt(second[i]);

        leaveFromNestedIfs(i, x, y);
        leaveFromTheContinuingBlock(i, x, y);
        leaveFromAnEndlessLoop(i, x);

        ifThen(x % 6u == 5u, [&] { returnEarly(); });
        write(reached, i, 1u);

        auto outer = var(0u);
        loop(outer.get() < 4u,
             [&]
             {
                 auto inner = var(0u);
                 loop(inner.get() < 3u,
                      [&]
                      {
                          auto place = outer.get() * 3u + inner.get();
                          ifThen(place == y % 13u,
                                 [&]
                                 {
                                     write(reached, i, 2u + place);
                                     returnEarly();
                                 });
                          inner += 1u;
                      });
                 outer += 1u;
             });
        write(finished, i, outer.get());
    }

    void leaveFromNestedIfs(const UInt& i, const UInt& x, const UInt& y)
    {
        auto step = var(0u);
        auto total = var(0u);
        loop(step.get() < 12u,
             [&]
             {
                 step += 1u;
                 ifThen(step.get() > x % 5u,
                        [&]
                        {
                            total += 100u;
                            ifThen((step.get() ^ y) % 4u == 0u,
                                   [&] { breakLoop(); },
                                   [&]
                                   {
                                       ifThen(step.get() % 2u == 0u,
                                              [&] { continueLoop(); });
                                       total += 1000u;
                                   });
                            total += 10000u;
                        });
                 total += step.get();
             });
        write(totals, i, total.get());
        write(steps, i, step.get());
    }

    void leaveFromTheContinuingBlock(const UInt& i, const UInt& x, const UInt& y)
    {
        auto step = var(0u);
        auto total = var(0u);
        loop(
            step.get() < 20u,
            [&]
            {
                ifThen(step.get() % 3u == x % 3u, [&] { continueLoop(); });
                total += step.get();
            },
            [&]
            {
                step += 1u;
                breakLoopIf(total.get() > y % 50u);
            });
        write(continued, i, total.get() * 100u + step.get());
    }

    void leaveFromAnEndlessLoop(const UInt& i, const UInt& x)
    {
        auto always = Bool {};
        always.graph = i.graph;
        always.node = i.graph->addBoolConstant(true);

        auto remaining = var(x);
        auto digits = var(0u);
        loop(always,
             [&]
             {
                 remaining = remaining.get() / 10u;
                 digits += 1u;
                 ifThen(remaining.get() == 0u, [&] { breakLoop(); });
             });
        write(endless, i, digits.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<UIntOutputBuffer> totals;
    Uniform<UIntOutputBuffer> steps;
    Uniform<UIntOutputBuffer> continued;
    Uniform<UIntOutputBuffer> reached;
    Uniform<UIntOutputBuffer> finished;
    Uniform<UIntOutputBuffer> endless;
    EACP_SHADER(first, second, totals, steps, continued, reached, finished, endless)
};

// Each jump under a condition that is the same in every lane, in a loop with a
// continue and in one without.
struct UniformJumpsKernel final : ComputeKernel
{
    UniformJumpsKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = asUInt(first[i]);
        auto y = asUInt(second[i]);
        auto step = var(0u);
        auto total = var(0u);

        loop(step.get() < x % 9u,
             [&]
             {
                 step += 1u;
                 ifThen(step.get() % 2u == y % 2u, [&] { continueLoop(); });
                 total += 1u;
                 ifThen(mode == 1u, [&] { continueLoop(); });
                 total += 10u;
                 ifThen(mode == 2u, [&] { breakLoop(); });
                 total += 100u;
             });
        write(split, i, total.get());

        auto other = var(0u);
        loop(other.get() < y % 9u,
             [&]
             {
                 other += 1u;
                 ifThen(mode == 3u, [&] { breakLoop(); });
                 total += 1000u;
                 ifThen(mode == 4u,
                        [&]
                        {
                            ifThen(other.get() == x % 9u, [&] { returnEarly(); });
                            total += 1u;
                        });
                 ifThen(mode == 5u, [&] { returnEarly(); });
             });
        write(joined, i, total.get());

        ifThen(mode == 6u, [&] { returnEarly(); });
        write(last, i, step.get() + other.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<UIntOutputBuffer> split;
    Uniform<UIntOutputBuffer> joined;
    Uniform<UIntOutputBuffer> last;
    Uniform<UInt> mode;
    EACP_SHADER(first, second, split, joined, last, mode)
};

// Locals of each type, whose values are taken before they are assigned again.
struct RememberingKernel final : ComputeKernel
{
    RememberingKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = asUInt(second[i]);

        auto current = var(first[i]);
        auto taken = current.get();
        auto before = var(taken);
        current = taken * 2.0f;
        write(floats, i, before.get() - current.get());
        write(late, i, taken);

        auto low = var(toInt(x));
        auto high = var(toInt(i));
        auto wasSwapped = var(false);
        ifThen(low.get() > high.get(),
               [&]
               {
                   auto kept = var(low.get());
                   low = high.get();
                   high = kept.get();
                   wasSwapped = true;
               });
        write(signeds, i, low.get() * 3 + high.get());
        write(swaps, i, select(wasSwapped.get(), 1u, 0u));

        auto previous = var(0u);
        auto latest = var(1u);
        auto running = var(true);
        loop(running.get(),
             [&]
             {
                 auto kept = var(latest.get());
                 latest += previous.get();
                 previous = kept.get();
                 running = latest.get() < x % 200u;
             });
        write(unsigneds, i, previous.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<OutputBuffer> floats;
    Uniform<OutputBuffer> late;
    Uniform<IntOutputBuffer> signeds;
    Uniform<UIntOutputBuffer> swaps;
    Uniform<UIntOutputBuffer> unsigneds;
    EACP_SHADER(first, second, floats, late, signeds, swaps, unsigneds)
};

// One expression of a local before, on both sides of and after its assignments,
// some of which only a later pass of the loop sees.
struct RepeatingKernel final : ComputeKernel
{
    RepeatingKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto y = asUInt(second[i]);
        auto value = var(asUInt(first[i]) % 100u);
        auto step = var(0u);
        auto total = var(0u);
        auto tripled = [&] { return value.get() * 3u; };

        write(before, i, tripled() + 1u);

        loop(step.get() < y % 7u,
             [&]
             {
                 total += tripled();
                 ifThen(
                     tripled() % 2u == 0u,
                     [&]
                     {
                         value += 1u;
                         total += tripled();
                     },
                     [&] { total += tripled() * 5u; });
                 total += tripled();
                 value += step.get();
                 step += 1u;
             });

        write(after, i, tripled() + total.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<UIntOutputBuffer> before;
    Uniform<UIntOutputBuffer> after;
    EACP_SHADER(first, second, before, after)
};

// Reads of each type, at indices most of which are past the end, with and
// without a mask.
struct ReadingKernel final : ComputeKernel
{
    ReadingKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto x = asUInt(first[i]);
        write(everyLane, i, counts[i] + counts[x] + asUInt(toFloat(offsets[i])));

        auto total = var(offsets[x % 64u]);
        ifThen(x % 2u == 0u,
               [&]
               {
                   total += toInt(counts[x]) + offsets[i];
                   write(someLanes, i, first[x] + second[x % 100u]);
               });

        auto at = var(i);
        loop(counts[at.get()] % 5u != 0u,
             [&]
             {
                 total += offsets[at.get() + 1u];
                 at += 3u;
             });
        write(signeds, i, total.get());
        write(ends, i, at.get());
    }

    Uniform<InputBuffer> first;
    Uniform<InputBuffer> second;
    Uniform<UIntInputBuffer> counts;
    Uniform<IntInputBuffer> offsets;
    Uniform<UIntOutputBuffer> everyLane;
    Uniform<OutputBuffer> someLanes;
    Uniform<IntOutputBuffer> signeds;
    Uniform<UIntOutputBuffer> ends;
    EACP_SHADER(first, second, counts, offsets, everyLane, someLanes, signeds, ends)
};

struct UnevenLoopKernel final : ComputeKernel
{
    UnevenLoopKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto last = trips[i];
        auto value = var(input[i]);
        auto step = var(0u);

        loop(step.get() < last,
             [&]
             {
                 value = value.get() * 0.99f + 0.01f;
                 step += 1u;
             });

        write(output, i, value.get());
    }

    Uniform<InputBuffer> input;
    Uniform<UIntInputBuffer> trips;
    Uniform<OutputBuffer> output;
    EACP_SHADER(input, trips, output)
};
} // namespace CpuComputeTests
