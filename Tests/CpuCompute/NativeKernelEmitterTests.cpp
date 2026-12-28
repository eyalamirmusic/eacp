#include "Common.h"
#include "GeneratedKernels.h"

#include <eacp/GPU/CpuCompute/NativeKernelEmitter.h>
#include <eacp/GPU/CpuCompute/NativeSourceText.h>

#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::GPU::CpuCompute;
using namespace CpuComputeTests;

namespace NativeKernelEmitterTests
{
namespace
{
struct BodyKernel final : ComputeKernel
{
    using Body = std::function<void(BodyKernel&)>;

    explicit BodyKernel(Body bodyToRecord)
        : body(bodyToRecord)
    {
        compile();
    }

    void define() override { body(*this); }

    using ComputeKernel::atomicAdd;
    using ComputeKernel::atomicMax;
    using ComputeKernel::caseOf;
    using ComputeKernel::groupId;
    using ComputeKernel::ifThen;
    using ComputeKernel::loop;
    using ComputeKernel::privateArray;
    using ComputeKernel::shared;
    using ComputeKernel::storageBarrier;
    using ComputeKernel::switchOn;
    using ComputeKernel::threadId;
    using ComputeKernel::var;
    using ComputeKernel::write;

    Body body;
    Uniform<InputBuffer> input;
    Uniform<UIntInputBuffer> indices;
    Uniform<OutputBuffer> output;
    Uniform<AtomicBuffer> counters;
    Uniform<Float> gain;
    Uniform<OutputBuffer> other;
    EACP_SHADER(input, indices, output, counters, gain, other)
};

NativeKernelSource emitBody(const BodyKernel::Body& body)
{
    return emitNativeKernel(BodyKernel {body}.graph(), {"Tests", "kernel"});
}

bool isRefusedFor(const BodyKernel::Body& body, std::string_view construct)
{
    auto source = emitBody(body);
    auto isNamed = Strings::contains(source.reason, construct);

    if (!isNamed)
        Console::print(Strings::format("    the reason is \"{}\"", source.reason));

    return !source.isValid() && source.text.empty() && isNamed;
}

bool hasOnce(const NativeKernelSource& source, std::string_view text)
{
    auto at = source.text.find(text);
    return at != std::string::npos && at == source.text.rfind(text);
}

Vector<std::string> getDeclaredVariables(std::string_view code)
{
    constexpr auto declaration = std::string_view {"auto "};
    auto variables = Vector<std::string> {};

    Strings::forEachLine(
        code,
        [&](std::string_view line)
        {
            auto statement = Strings::trimmedView(line);

            if (statement.starts_with(declaration))
                variables.add(std::string {Strings::split(statement, ' ')[1]});
        });

    return variables;
}
} // namespace

auto tSwitch = test("NativeKernelEmitter/refusesASwitch") = []
{
    check(isRefusedFor(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto store = [&] { kernel.write(kernel.output, i, kernel.gain); };
            kernel.switchOn(i % 3u, kernel.caseOf(1, store));
        },
        "a switch"));
};

auto tLocals = test("NativeKernelEmitter/refusesLocalsOfOtherTypes") = []
{
    check(isRefusedFor(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto pair = kernel.var(toHalf(kernel.input.read2(i)));
            kernel.write(kernel.output, i, toFloat(pair.get().x()));
        },
        "a local variable of type"));

    check(isRefusedFor(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto values = kernel.privateArray(kernel.gain, kernel.gain);
            kernel.write(kernel.output, i, values[i]);
        },
        "a private array"));
};

auto tContinuingLocal =
    test("NativeKernelEmitter/refusesABodysLocalInTheContinuingBlock") = []
{
    check(isRefusedFor(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto step = kernel.var(0u);
            auto next = std::unique_ptr<Var<UInt>> {};
            kernel.loop(
                step.get() < i,
                [&] { next.reset(new Var<UInt> {kernel.var(step.get() + 1u)}); },
                [&] { step = next->get(); });
            kernel.write(kernel.output, i, kernel.gain);
        },
        "outside the block that declares it"));
};

auto tBarrier = test("NativeKernelEmitter/refusesABarrierOrThreadgroupMemory") = []
{
    check(isRefusedFor(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            kernel.write(kernel.output, i + 1u, kernel.gain);
            kernel.storageBarrier();
            kernel.write(kernel.output, i, kernel.output[i + 1u]);
        },
        "a barrier"));

    check(isRefusedFor(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto tile = kernel.shared<Float>(64);
            kernel.write(tile, i % 64u, kernel.input[i]);
            kernel.write(kernel.output, i, kernel.gain);
        },
        "threadgroup memory"));
};

auto tAtomic = test("NativeKernelEmitter/refusesAnAtomicMinimumOrMaximum") = []
{
    check(isRefusedFor([](BodyKernel& kernel)
                       { kernel.atomicMax(kernel.counters, kernel.threadId(), 1u); },
                       "an atomic minimum, maximum"));
};

auto tGroup = test("NativeKernelEmitter/refusesAValueOfTheGroupId") = []
{
    check(isRefusedFor(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto scaled = toFloat(kernel.groupId() * 3u);
            kernel.write(kernel.output, i, scaled);
        },
        "the group id"));
};

auto tStraightLine = test("NativeKernelEmitter/givesAStraightLineKernelNoMasks") = []
{
    auto source = emitNativeKernel(SmoothKernel {}.graph(), {"Tests", "kernel"});
    check(!Strings::contains(source.text, "leadingLanes"));
    check(!Strings::contains(source.text, "Active("));
};

auto tExpressions = test("NativeKernelEmitter/refusesWhatItHasNoOperationFor") = []
{
    auto storing = [](auto makeValue)
    {
        return [makeValue](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            kernel.write(kernel.output, i, makeValue(kernel, i));
        };
    };

    auto checkRefused = [&](auto function, std::string_view functionName)
    {
        check(isRefusedFor(storing([function](BodyKernel& kernel, const UInt& i)
                                   { return function(kernel.input[i]); }),
                           Strings::format("the function {}", functionName)));
    };

    checkRefused([](const Float& x) { return asin(x); }, "asin");
    checkRefused([](const Float& x) { return acos(x); }, "acos");
    checkRefused([](const Float& x) { return sinh(x); }, "sinh");
    checkRefused([](const Float& x) { return cosh(x); }, "cosh");
    checkRefused([](const Float& x) { return asinh(x); }, "asinh");
    checkRefused([](const Float& x) { return acosh(x); }, "acosh");
    checkRefused([](const Float& x) { return atanh(x); }, "atanh");
    checkRefused([](const Float& x) { return erf(x); }, "eacpErf");

    check(isRefusedFor(storing([](BodyKernel& kernel, const UInt& i)
                               { return kernel.input[i / (i + 1u)]; }),
                       "an integer division"));

    check(isRefusedFor(storing([](BodyKernel& kernel, const UInt& i)
                               { return toFloat(toInt(i) / 3); }),
                       "the operator /"));

    check(isRefusedFor(storing([](BodyKernel& kernel, const UInt& i)
                               { return asin(kernel.input.read4(i)).x(); }),
                       "the function asin"));

    check(isRefusedFor(storing(
                           [](BodyKernel& kernel, const UInt& i)
                           {
                               auto pair = uint2(i, i);
                               return kernel.input[(pair / uint2(i, 5u)).x()];
                           }),
                       "an integer division"));
};

auto tVectorOperation =
    test("NativeKernelEmitter/writesAVectorOperationAsOneForEachComponent") = []
{
    auto source = emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto scaled = kernel.input.read3(i) * sin(kernel.input[i]);
            kernel.write(kernel.output, i, scaled);
        });

    check(hasOnce(source, "esimd::fastSin("), source.text);
    check(hasOnce(source, "inputValue.x * sine"), source.text);
    check(hasOnce(source, "inputValue.y * sine"), source.text);
    check(hasOnce(source, "inputValue.z * sine"), source.text);
    check(hasOnce(source, "Float3Lanes {"), source.text);
};

auto tGeometricFunction = test(
    "NativeKernelEmitter/computesOnceWhatAGeometricFunctionsComponentsShare") = []
{
    auto source = emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto direction = kernel.input.read3(i);
            auto unit = normalize(direction);
            auto turned = reflect(unit, direction) + unit * length(direction);
            kernel.write(kernel.output, i, turned);
        });

    check(source.isValid(), source.reason);
    check(hasOnce(source, "inputValue.x * inputValue.x"), source.text);
    check(hasOnce(source, "inverseSqrt("), source.text);
    check(hasOnce(source, "F32::sqrt("), source.text);
    check(hasOnce(source, "auto cosine"), source.text);
};

auto tConstructorVariables =
    test("NativeKernelEmitter/runNamesNoVariableOfTheConstructor") = []
{
    forEachGeneratedKernel(
        [](const ComputeKernel& kernel, std::string_view name)
        {
            auto source = emitNativeKernel(kernel.graph(),
                                           {"CpuComputeTests", std::string {name}});
            auto text = std::string_view {source.text};
            auto runBegin = text.find("Kernel::run(");
            check(runBegin != std::string_view::npos);

            auto constructor = text.substr(0, runBegin);
            auto run = NativeExpression {{}, {std::string {text.substr(runBegin)}}};

            for (const auto& variable: getDeclaredVariables(constructor))
                check(!run.names(variable)
                          || run.names(Strings::concat("auto ", variable)),
                      Strings::concat(name, ": ", variable));
        });
};

auto tUnsharedConstructorValue =
    test("NativeKernelEmitter/onlyASharedConstructorValueBecomesAMember") = []
{
    auto emitLength = [](bool sharesSquare)
    {
        return emitBody(
            [=](BodyKernel& kernel)
            {
                auto i = kernel.threadId();
                auto vector = float2(kernel.gain, 2.0f);
                auto scale = length(vector);

                if (sharesSquare)
                    scale = scale + dot(vector, vector);

                kernel.write(kernel.output, i, kernel.input[i] * scale);
            });
    };

    check(!Strings::contains(emitLength(false).text, "F32 dot"));
    check(hasOnce(emitLength(true), "F32 dot"));
};

auto tMaskedVectorStore =
    test("NativeKernelEmitter/givesAVectorStoreInABranchOneIndex") = []
{
    auto source = emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto value = kernel.input.read3(i);
            kernel.ifThen(i % 3u == 0u,
                          [&] { kernel.write(kernel.output, i * 5u + 2u, value); });
        });

    check(source.isValid(), source.reason);
    check(hasOnce(source, "auto sum"), source.text);
};

auto tLongFunction =
    test("NativeKernelEmitter/refusesAFunctionNamePastTheMargin") = []
{
    auto source = emitNativeKernel(CrossfadeKernel {}.graph(),
                                   {"Tests", std::string(60, 'k')});
    check(!source.isValid() && !source.reason.empty());
};

auto tText =
    test("NativeKernelEmitter/theTextIsTheSameEachTimeAndFitsTheMargin") = []
{
    constexpr auto margin = std::size_t {85};

    forEachGeneratedKernel(
        [&](const ComputeKernel& kernel, std::string_view name)
        {
            auto kernelName =
                NativeKernelName {"CpuComputeTests", std::string {name}};
            auto source = emitNativeKernel(kernel.graph(), kernelName);

            check(source.isValid());
            check(source.text == emitNativeKernel(kernel.graph(), kernelName).text);

            Strings::forEachLine(source.text,
                                 [&](std::string_view line)
                                 {
                                     check(line.size() <= margin);
                                     check(!line.ends_with(' '));
                                 });
        });
};

namespace
{
int countOf(std::string_view text, std::string_view part)
{
    auto count = 0;

    for (auto at = text.find(part); at != std::string_view::npos;
         at = text.find(part, at + part.size()))
        ++count;

    return count;
}

// A kernel in blocks has a loop before, between and after its array calls.
constexpr auto blockLoop = std::string_view {"forEachBlockRegister("};

bool usesBlocks(const NativeKernelSource& source)
{
    auto isInBlocks = Strings::contains(source.text, "forEachBlock<128>(threads,");
    check(source.isValid(), source.reason);
    check(isInBlocks != Strings::contains(source.text, "forEachRegister("));
    check(isInBlocks == Strings::contains(source.text, blockLoop));
    return isInBlocks;
}

bool usesBlocks(const ComputeKernel& kernel)
{
    return usesBlocks(emitNativeKernel(kernel.graph(), {"Tests", "kernel"}));
}
} // namespace

auto tBlocks = test("NativeKernelEmitter/callsArrayFunctionsBetweenLoops") = []
{
    auto source =
        emitNativeKernel(DampedSineKernel {}.graph(), {"Tests", "dampedSine"});
    auto text = std::string_view {source.text};

    check(usesBlocks(source));
    check(countOf(text, blockLoop) == 2, source.text);
    check(countOf(text, "loadLanes(") == 2, source.text);
    check(countOf(text, "alignas(64) float") == 3, source.text);
    check(
        hasOnce(source, "esimd::exp(exponential3Block, exponential3Block, count);"),
        source.text);
    check(hasOnce(source, "esimd::fastSin(sine6Block, sine6Block, count);"),
          source.text);
    check(hasOnce(source, "auto asValue = F32::load(asValueBlock + lane);"),
          source.text);
};

auto tBlockKernels =
    test("NativeKernelEmitter/runsStraightLinesWithArrayFunctionsInBlocks") = []
{
    check(usesBlocks(SineExpKernel {}));
    check(usesBlocks(PowKernel {}));
    check(usesBlocks(StagedKernel {}));
    check(usesBlocks(TwoArgumentKernel {}));
    check(usesBlocks(VectorStagesKernel {}));
    check(usesBlocks(InPlaceKernel {}));

    check(!usesBlocks(ReadBackKernel {}));
    check(!usesBlocks(CrossfadeKernel {}));
    check(!usesBlocks(DotNormalizeKernel {}));
    check(!usesBlocks(CompositeKernel {}));
    check(!usesBlocks(UniformGeometryKernel {}));
};

auto tChainedCalls =
    test("NativeKernelEmitter/passesAnArrayFunctionsResultToTheNextUncopied") = []
{
    auto source = emitNativeKernel(SineExpKernel {}.graph(), {"Tests", "sineExp"});

    check(countOf(source.text, blockLoop) == 2, source.text);
    check(countOf(source.text, "F32::store(") == 1, source.text);
};

auto tRegisterKernels =
    test("NativeKernelEmitter/runsOtherKernelsARegisterAtATime") = []
{
    check(!usesBlocks(emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto value = kernel.input[i];
            kernel.ifThen(value > 0.0f,
                          [&] { kernel.write(kernel.output, i, exp(value)); });
        })));

    check(!usesBlocks(emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto value = kernel.var(sin(kernel.input[i]));
            auto step = kernel.var(0u);
            kernel.loop(step.get() < 3u,
                        [&]
                        {
                            value = sin(value.get());
                            step = step.get() + 1u;
                        });
            kernel.write(kernel.output, i, value.get());
        })));

    check(!usesBlocks(emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto root = sqrt(kernel.input[i]);
            kernel.write(kernel.output, i, root * exp(kernel.gain));
        })));

    check(!usesBlocks(emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            kernel.atomicAdd(kernel.counters, i, toUInt(exp(kernel.input[i])));
        })));
};

auto tMovedReads =
    test("NativeKernelEmitter/readsNoBufferAheadOfAStoreThatMayChangeIt") = []
{
    check(!usesBlocks(emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            kernel.write(kernel.output, i, exp(kernel.output[i + 1u]));
        })));

    check(!usesBlocks(emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            auto before = kernel.output[i];
            kernel.write(kernel.output, i + 1u, exp(before));
        })));
};

auto tSharedOutputs =
    test("NativeKernelEmitter/readsNoOutputAheadOfAStoreToAnother") = []
{
    check(usesBlocks(emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            kernel.write(kernel.output, i, exp(kernel.other[i]));
            kernel.write(kernel.other, i, sin(kernel.input[i]));
        })));

    check(!usesBlocks(emitBody(
        [](BodyKernel& kernel)
        {
            auto i = kernel.threadId();
            kernel.write(kernel.output, i, sin(kernel.input[i]));
            kernel.write(kernel.other, i, exp(kernel.other[i]));
        })));

    check(!usesBlocks(SharedOutputKernel {}));
};

auto tManyArrays =
    test("NativeKernelEmitter/keepsAKernelOfTooManyArraysInRegisters") = []
{
    auto emitSines = [](int count)
    {
        return emitBody(
            [=](BodyKernel& kernel)
            {
                auto i = kernel.threadId();
                auto sum = kernel.input[i];

                for (auto which = 1; which <= count; ++which)
                    sum = sum + sin(kernel.input[i + (unsigned) which]);

                kernel.write(kernel.output, i, sum);
            });
    };

    check(usesBlocks(emitSines(32)));
    check(!usesBlocks(emitSines(33)));
};
} // namespace NativeKernelEmitterTests
