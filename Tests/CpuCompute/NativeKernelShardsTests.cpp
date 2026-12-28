#include "Common.h"
#include "StreamKernels.h"

#include <eacp/GPU/Codegen/ShaderBuilder.h>
#include <eacp/GPU/CpuCompute/NativeKernelShards.h>

#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <string>
#include <string_view>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::GPU::CpuCompute;
using namespace CpuComputeTests;

namespace NativeKernelShardsTests
{
namespace
{
constexpr auto manyShards = 8;

struct AddKernel final : ComputeKernel
{
    explicit AddKernel(float amountToAdd = 1.0f)
        : amount(amountToAdd)
    {
        compile();
    }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] + amount);
    }

    float amount;
    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    EACP_SHADER(input, output)
};

struct SameCodeKernel final : ComputeKernel
{
    SameCodeKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] + 1.0f);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    EACP_SHADER(input, output)
};

struct BarrierKernel final : ComputeKernel
{
    BarrierKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i]);
        storageBarrier();
        write(output, i, output[i] + 1.0f);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    EACP_SHADER(input, output)
};

int countOf(std::string_view text, std::string_view wanted)
{
    auto count = 0;

    for (auto at = text.find(wanted); at != std::string_view::npos;
         at = text.find(wanted, at + wanted.size()))
        ++count;

    return count;
}

int registrationsIn(const Vector<std::string>& sources)
{
    auto count = 0;

    for (const auto& source: sources)
        count += countOf(source, "NativeKernelRegistration {");

    return count;
}

int emptyShardsIn(const Vector<std::string>& sources)
{
    return static_cast<int>(std::ranges::count_if(
        sources,
        [](const std::string& source) { return registrationsIn({source}) == 0; }));
}

int changedShards(const Vector<std::string>& a, const Vector<std::string>& b)
{
    auto count = 0;

    for (auto shard = 0; shard < a.size(); ++shard)
        if (a[shard] != b[shard])
            ++count;

    return count;
}
} // namespace

auto tShardOrder = test("NativeKernelShards/theOrderOfTheKernelsDoesNotMatter") = []
{
    auto forwards = NativeKernelShards {};
    forwards.add(AddKernel {}.graph());
    forwards.add(CrossfadeKernel {}.graph());
    forwards.add(SmoothKernel {}.graph());
    forwards.add(SameCodeKernel {}.graph());

    auto backwards = NativeKernelShards {};
    backwards.add(SameCodeKernel {}.graph());
    backwards.add(SmoothKernel {}.graph());
    backwards.add(CrossfadeKernel {}.graph());
    backwards.add(AddKernel {}.graph());

    check(forwards.sources(1) == backwards.sources(1));
    check(forwards.sources(manyShards) == backwards.sources(manyShards));
    check(registrationsIn(forwards.sources(1)) == 3);
    check(registrationsIn(forwards.sources(manyShards)) == 3);
};

auto tShardDuplicates =
    test("NativeKernelShards/kernelsGeneratingTheSameCodeCountOnce") = []
{
    auto shards = NativeKernelShards {};
    shards.add(AddKernel {}.graph());
    shards.add(AddKernel {}.graph());
    shards.add(SameCodeKernel {}.graph());
    check(shards.generatedCount() == 1);
    check(registrationsIn(shards.sources(manyShards)) == 1);

    shards.add(AddKernel {2.0f}.graph());
    check(shards.generatedCount() == 2);
    check(registrationsIn(shards.sources(manyShards)) == 2);
};

auto tShardEmpty = test("NativeKernelShards/aShardWithNoKernelIsAFileToo") = []
{
    auto shards = NativeKernelShards {};
    check(shards.sources(manyShards).size() == manyShards);
    check(emptyShardsIn(shards.sources(manyShards)) == manyShards);

    shards.add(AddKernel {}.graph());
    auto sources = shards.sources(manyShards);
    check(sources.size() == manyShards);
    check(emptyShardsIn(sources) == manyShards - 1);
    check(std::ranges::none_of(sources, &std::string::empty));
};

auto tShardEdit =
    test("NativeKernelShards/anEditedKernelChangesOnlyItsOwnShard") = []
{
    auto before = NativeKernelShards {};
    before.add(AddKernel {1.0f}.graph());
    before.add(CrossfadeKernel {}.graph());
    before.add(SmoothKernel {}.graph());

    auto after = NativeKernelShards {};
    after.add(AddKernel {2.0f}.graph());
    after.add(CrossfadeKernel {}.graph());
    after.add(SmoothKernel {}.graph());

    check(changedShards(before.sources(manyShards), after.sources(manyShards)) == 1);
};

auto tShardRefusals =
    test("NativeKernelShards/aRefusedKernelIsListedOnceWithItsReason") = []
{
    auto shards = NativeKernelShards {};
    shards.add(BarrierKernel {}.graph());
    shards.add(BarrierKernel {}.graph());

    check(shards.generatedCount() == 0);
    check(shards.refused().size() == 1);

    const auto& refusal = shards.refused().front();
    check(refusal.name.ends_with("BarrierKernel"), refusal.name);
    check(refusal.reason.find("barrier") != std::string::npos, refusal.reason);
};

auto tShardUnnamed =
    test("NativeKernelShards/aRefusedKernelWithNoTypeIsNamedAfterItsSlots") = []
{
    auto graph = BarrierKernel {}.graph();
    graph.setShaderName({});

    auto shards = NativeKernelShards {};
    shards.add(graph);

    const auto& refusal = shards.refused().front();
    check(refusal.name == "unnamed kernel (input, output)", refusal.name);
};

auto tShardRender = test("NativeKernelShards/aRenderShaderIsIgnored") = []
{
    auto builder = ShaderBuilder {};
    auto position = builder.vertexInput<Float2>();
    builder.position(float4(position, 0.0f, 1.0f));
    builder.fragment(float4(builder.varying(position), 0.0f, 1.0f));

    auto shards = NativeKernelShards {};
    shards.add(builder.graph());

    check(shards.generatedCount() == 0);
    check(shards.refused().empty());
};
} // namespace NativeKernelShardsTests
