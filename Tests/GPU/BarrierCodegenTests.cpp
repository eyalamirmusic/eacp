#include "CodegenCommon.h"

// The two barriers beyond the workgroup one: the storage barrier, which orders
// what the group stored to its buffers, and the uniform load, which reads a
// shared element every thread of the group agrees on. WGSL names both; the
// other dialects spell them from the barriers they already have.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace BarrierCodegenTests
{
namespace
{
constexpr auto groupSize = (int) ComputePass::threadGroupWidth;

// Every thread doubles its element into `stored`, and after the barrier reads
// the element its neighbour in the group stored.
struct StorageExchangeKernel
{
    explicit StorageExchangeKernel(BarrierMemory memory)
    {
        input = builder.inputBuffer();
        stored = builder.outputBuffer();
        exchanged = builder.outputBuffer();
        auto id = builder.threadId();

        builder.write(stored, id, input[id] * 2.f);
        builder.barrier(memory);
        builder.write(exchanged, id, stored[id ^ 1u]);
    }

    const ShaderGraph& graph() const { return builder.graph(); }

    ShaderBuilder builder;
    InputBuffer input;
    OutputBuffer stored;
    OutputBuffer exchanged;
};

// A value computed from a buffer before a storage barrier is computed again
// after it: what the rest of the group stored may have changed it.
struct StaleAcrossBarrierKernel
{
    explicit StaleAcrossBarrierKernel(BarrierMemory memory)
    {
        source = builder.outputBuffer();
        before = builder.outputBuffer();
        after = builder.outputBuffer();
        auto id = builder.threadId();
        auto scaled = source[id ^ 1u] * 3.f + 1.f;

        builder.write(before, id, scaled);
        builder.barrier(memory);
        builder.write(after, id, scaled);
    }

    const ShaderGraph& graph() const { return builder.graph(); }

    ShaderBuilder builder;
    OutputBuffer source;
    OutputBuffer before;
    OutputBuffer after;
};

// Each group stages its inputs, and every thread reads back the group's first
// one uniformly - and branches on it around a barrier, which is the shape WGSL
// accepts only from a uniform value.
struct UniformLoadKernel
{
    UniformLoadKernel()
    {
        input = builder.inputBuffer();
        output = builder.outputBuffer();
        auto id = builder.threadId();
        auto lane = builder.localId();
        auto tile = builder.shared<Float>(groupSize);

        builder.write(tile, lane, input[id]);
        builder.barrier();

        auto first = builder.workgroupUniformLoad(tile, 0u);
        builder.ifThen(first > -1000.f, [&] { builder.barrier(); });

        builder.write(output, id, first + input[id]);
    }

    const ShaderGraph& graph() const { return builder.graph(); }

    ShaderBuilder builder;
    InputBuffer input;
    OutputBuffer output;
};

// A uniform load nothing reads still barriers: every thread of the group has
// to reach it whether or not the value is used.
struct UnreadUniformLoadKernel
{
    UnreadUniformLoadKernel()
    {
        input = builder.inputBuffer();
        output = builder.outputBuffer();
        auto id = builder.threadId();
        auto lane = builder.localId();
        auto tile = builder.shared<Float>(groupSize);

        builder.write(tile, lane, input[id]);
        builder.workgroupUniformLoad(tile, 0u);
        builder.write(output, id, input[id]);
    }

    const ShaderGraph& graph() const { return builder.graph(); }

    ShaderBuilder builder;
    InputBuffer input;
    OutputBuffer output;
};

// Both inside a function: settle storage-barriers and reads the group's first
// staged value uniformly, so it is a statement call, and on Metal takes the
// tile as a threadgroup parameter. At the call the kernel's read of `source`
// no longer stands: `own` is read again after it.
struct BarrierFunctionKernel
{
    BarrierFunctionKernel()
    {
        input = builder.inputBuffer();
        source = builder.outputBuffer();
        before = builder.outputBuffer();
        after = builder.outputBuffer();
        auto id = builder.threadId();
        auto lane = builder.localId();
        auto tile = builder.shared<Float>(groupSize);

        auto settle = builder.function<Float(Float)>(
            "settle",
            [&](Float x)
            {
                builder.storageBarrier();
                return x + builder.workgroupUniformLoad(tile, 0u);
            });

        builder.write(tile, lane, input[id]);
        builder.write(source, id, input[id] * 2.f);

        auto own = source[id] * 3.f + 1.f;
        builder.write(before, id, own);

        auto settled = settle(own);
        builder.write(after, id, settled + own + source[id ^ 1u]);
    }

    const ShaderGraph& graph() const { return builder.graph(); }

    ShaderBuilder builder;
    InputBuffer input;
    OutputBuffer source;
    OutputBuffer before;
    OutputBuffer after;
};

constexpr auto barrierFunctionMetal =
    std::string_view {R"golden(#include <metal_stdlib>
using namespace metal;

struct Uniforms
{
    uint count;
};

float fn_settle(float v0, threadgroup float* s0)
{
    threadgroup_barrier(mem_flags::mem_device);
    threadgroup_barrier(mem_flags::mem_threadgroup);
    float v1 = s0[0u];
    threadgroup_barrier(mem_flags::mem_threadgroup);
    return (v0 + v1);
}

kernel void computeMain(device const float* buffer0 [[buffer(0)]],
    device float* buffer1 [[buffer(1)]],
    device float* buffer2 [[buffer(2)]],
    device float* buffer3 [[buffer(3)]],
    constant Uniforms& uniforms [[buffer(16)]],
    uint gid [[thread_position_in_grid]],
    uint lid [[thread_position_in_threadgroup]])
{
    threadgroup float s0[64];
    float t0 = buffer0[gid];
    s0[lid] = t0;
    buffer1[gid] = (t0 * 2.0);
    float t1 = ((buffer1[gid] * 3.0) + 1.0);
    buffer2[gid] = t1;
    float v2 = fn_settle(t1, s0);
    float t2 = ((buffer1[gid] * 3.0) + 1.0);
    buffer3[gid] = ((v2 + t2) + buffer1[(gid ^ 1u)]);
}
)golden"};

constexpr auto barrierFunctionHlsl = std::string_view {R"golden(struct Uniforms
{
    uint count;
};

cbuffer UniformsCB : register(b0)
{
    Uniforms uniforms;
};

StructuredBuffer<float> buffer0 : register(t0);
RWStructuredBuffer<float> buffer1 : register(u1);
RWStructuredBuffer<float> buffer2 : register(u2);
RWStructuredBuffer<float> buffer3 : register(u3);

groupshared float s0[64];

float fn_settle(float v0)
{
    DeviceMemoryBarrierWithGroupSync();
    GroupMemoryBarrierWithGroupSync();
    float v1 = s0[0u];
    GroupMemoryBarrierWithGroupSync();
    return (v0 + v1);
}

[numthreads(64, 1, 1)]
void computeMain(uint3 threadId : SV_DispatchThreadID, uint3 localThread : SV_GroupThreadID)
{
    uint gid = threadId.x;
    uint lid = localThread.x;
    float t0 = buffer0[gid];
    s0[lid] = t0;
    buffer1[gid] = (t0 * 2.0);
    float t1 = ((buffer1[gid] * 3.0) + 1.0);
    buffer2[gid] = t1;
    float v2 = fn_settle(t1);
    float t2 = ((buffer1[gid] * 3.0) + 1.0);
    buffer3[gid] = ((v2 + t2) + buffer1[(gid ^ 1u)]);
}
)golden"};

constexpr auto barrierFunctionGlsl = std::string_view {R"golden(#version 450

layout(std140, set = 0, binding = 16) uniform Uniforms
{
    uint count;
} uniforms;

layout(std430, set = 0, binding = 0) readonly buffer Buffer0
{
    float buffer0[];
};
layout(std430, set = 0, binding = 1) buffer Buffer1
{
    float buffer1[];
};
layout(std430, set = 0, binding = 2) buffer Buffer2
{
    float buffer2[];
};
layout(std430, set = 0, binding = 3) buffer Buffer3
{
    float buffer3[];
};

shared float s0[64];

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

float fn_settle(float v0)
{
    memoryBarrierBuffer();
    barrier();
    memoryBarrierShared();
    barrier();
    float v1 = s0[0u];
    memoryBarrierShared();
    barrier();
    return (v0 + v1);
}

void main()
{
    uint gid = gl_GlobalInvocationID.x;
    uint lid = gl_LocalInvocationID.x;
    float t0 = buffer0[gid];
    s0[lid] = t0;
    buffer1[gid] = (t0 * 2.0);
    float t1 = ((buffer1[gid] * 3.0) + 1.0);
    buffer2[gid] = t1;
    float v2 = fn_settle(t1);
    float t2 = ((buffer1[gid] * 3.0) + 1.0);
    buffer3[gid] = ((v2 + t2) + buffer1[(gid ^ 1u)]);
}
)golden"};

constexpr auto barrierFunctionWgsl = std::string_view {R"golden(struct Uniforms
{
    count: u32,
}

@group(0) @binding(0) var<uniform> uniforms: Uniforms;

@group(0) @binding(1) var<storage, read> buffer0: array<f32>;
@group(0) @binding(2) var<storage, read_write> buffer1: array<f32>;
@group(0) @binding(3) var<storage, read_write> buffer2: array<f32>;
@group(0) @binding(4) var<storage, read_write> buffer3: array<f32>;

var<workgroup> s0: array<f32, 64>;

fn fn_settle(v0: f32) -> f32
{
    storageBarrier();
    var v1: f32 = workgroupUniformLoad(&s0[0u]);
    return (v0 + v1);
}

@compute @workgroup_size(64, 1, 1)
fn computeMain(@builtin(global_invocation_id) gidIn: vec3<u32>,
    @builtin(local_invocation_id) lidIn: vec3<u32>,
    @builtin(num_workgroups) gridGroups: vec3<u32>)
{
    let gid: u32 = gidIn.x + gidIn.y * (gridGroups.x * 64u);
    let lid: u32 = lidIn.x;
    let t0: f32 = buffer0[gid];
    s0[lid] = t0;
    buffer1[gid] = (t0 * 2.0);
    let t1: f32 = ((buffer1[gid] * 3.0) + 1.0);
    buffer2[gid] = t1;
    var v2: f32 = fn_settle(t1);
    let t2: f32 = ((buffer1[gid] * 3.0) + 1.0);
    buffer3[gid] = ((v2 + t2) + buffer1[(gid ^ 1u)]);
}
)golden"};

Vector<float> barrierRunInput(int count)
{
    return ramp(count, 0.5f, 1.25f);
}
} // namespace

auto tStorageBarrierSpellings = test("Barrier/storageBarrierInEveryDialect") = []
{
    auto kernel = StorageExchangeKernel {BarrierMemory::Storage};
    const auto& graph = kernel.graph();

    checkAll(emitWgsl(graph), {"storageBarrier();"});
    checkNone(emitWgsl(graph), {"workgroupBarrier();"});
    checkAll(emitMetal(graph), {"threadgroup_barrier(mem_flags::mem_device);"});
    checkAll(emitHlsl(graph), {"DeviceMemoryBarrierWithGroupSync();"});
    checkNone(emitHlsl(graph), {"GroupMemoryBarrierWithGroupSync();"});
    checkAll(emitGlsl(graph), {"    memoryBarrierBuffer();\n    barrier();\n"});
    checkNone(emitGlsl(graph), {"memoryBarrierShared();"});

    expectGlslCompiles(graph);
};

auto tBothMemoriesSpellings = test("Barrier/workgroupAndStorageInEveryDialect") = []
{
    auto kernel = StorageExchangeKernel {BarrierMemory::WorkgroupAndStorage};
    const auto& graph = kernel.graph();

    checkAll(emitWgsl(graph), {"    workgroupBarrier();\n    storageBarrier();\n"});
    checkAll(emitMetal(graph),
             {"threadgroup_barrier(mem_flags::mem_device | "
              "mem_flags::mem_threadgroup);"});
    checkAll(emitHlsl(graph), {"AllMemoryBarrierWithGroupSync();"});
    checkAll(emitGlsl(graph),
             {"    memoryBarrierShared();\n    memoryBarrierBuffer();\n"
              "    barrier();\n"});

    expectGlslCompiles(graph);
};

// The default stays the workgroup barrier it always was.
auto tWorkgroupBarrierUnchanged = test("Barrier/theDefaultStaysWorkgroup") = []
{
    auto kernel = StorageExchangeKernel {BarrierMemory::Workgroup};
    const auto& graph = kernel.graph();

    checkAll(emitWgsl(graph), {"workgroupBarrier();"});
    checkNone(emitWgsl(graph), {"storageBarrier();"});
    checkAll(emitMetal(graph), {"threadgroup_barrier(mem_flags::mem_threadgroup);"});
    checkAll(emitHlsl(graph), {"GroupMemoryBarrierWithGroupSync();"});
    checkAll(emitGlsl(graph), {"    memoryBarrierShared();\n    barrier();\n"});
    checkNone(emitGlsl(graph), {"memoryBarrierBuffer();"});
};

auto tStorageBarrierRuns = test("Barrier/storageBarrierInEveryDialect/runs") = []
{
    constexpr auto count = 2 * groupSize;

    auto kernel = StorageExchangeKernel {BarrierMemory::Storage};
    auto executor = CpuCompute::Executor {kernel.graph()};
    expectPlans(executor);

    auto input = barrierRunInput(count);
    auto stored = filled(count, 0.f);
    auto exchanged = filled(count, 0.f);

    auto bindings = CpuCompute::Bindings {};
    bindings.set(kernel.input, input);
    bindings.set(kernel.stored, stored);
    bindings.set(kernel.exchanged, exchanged);
    check(executor.dispatch(bindings, count));

    for (auto i = 0; i < count; ++i)
        check(exchanged[i] == input[i ^ 1] * 2.f);
};

// Past a storage barrier the scaled read is spelled a second time rather than
// reused from before it; past a workgroup barrier, which orders no buffer, the
// first spelling stands.
auto tStorageBarrierRetiresBufferLocals =
    test("Barrier/aStorageBarrierRereadsTheBuffers") = []
{
    auto storage = StaleAcrossBarrierKernel {BarrierMemory::Storage};
    auto workgroup = StaleAcrossBarrierKernel {BarrierMemory::Workgroup};

    for (auto source: {emitMetal(storage.graph()),
                       emitHlsl(storage.graph()),
                       emitGlsl(storage.graph()),
                       emitWgsl(storage.graph())})
        check(occurrences(source, "* 3.0") == 2, source);

    for (auto source: {emitMetal(workgroup.graph()),
                       emitHlsl(workgroup.graph()),
                       emitGlsl(workgroup.graph()),
                       emitWgsl(workgroup.graph())})
        check(occurrences(source, "* 3.0") == 1, source);

    expectGlslCompiles(storage.graph());
};

auto tUniformLoadSpellings = test("Barrier/workgroupUniformLoadInEveryDialect") = []
{
    auto kernel = UniformLoadKernel {};
    const auto& graph = kernel.graph();

    auto wgsl = emitWgsl(graph);
    auto metal = emitMetal(graph);
    auto hlsl = emitHlsl(graph);
    auto glsl = emitGlsl(graph);

    // WGSL reads it in one builtin, so the two barriers written are the only
    // ones there are.
    checkAll(wgsl, {"workgroupUniformLoad(&s0[0u]);"});
    check(occurrences(wgsl, "workgroupBarrier();") == 2, wgsl);

    // Elsewhere it is a barrier, the read and a barrier.
    auto metalBarrier = "threadgroup_barrier(mem_flags::mem_threadgroup);";
    checkAll(metal, {" = s0[0u];"});
    check(occurrences(metal, metalBarrier) == 4, metal);

    checkAll(hlsl, {" = s0[0u];"});
    check(occurrences(hlsl, "GroupMemoryBarrierWithGroupSync();") == 4, hlsl);

    checkAll(glsl, {" = s0[0u];"});
    check(occurrences(glsl, "barrier();") == 4, glsl);

    for (const auto& source: {metal, hlsl, glsl})
        checkNone(source, {"workgroupUniformLoad"});

    expectGlslCompiles(graph);
};

auto tUnreadUniformLoadBarriers =
    test("Barrier/anUnreadUniformLoadStillBarriers") = []
{
    auto kernel = UnreadUniformLoadKernel {};
    const auto& graph = kernel.graph();

    checkAll(emitWgsl(graph), {"workgroupUniformLoad(&s0["});
    check(occurrences(emitHlsl(graph), "GroupMemoryBarrierWithGroupSync();") == 2);
    check(occurrences(emitGlsl(graph), "barrier();") == 2);

    expectGlslCompiles(graph);
};

auto tUniformLoadRuns = test("Barrier/workgroupUniformLoadInEveryDialect/runs") = []
{
    constexpr auto count = 3 * groupSize;

    auto kernel = UniformLoadKernel {};
    auto executor = CpuCompute::Executor {kernel.graph()};
    expectPlans(executor);

    auto input = barrierRunInput(count);
    auto output = filled(count, 0.f);

    auto bindings = CpuCompute::Bindings {};
    bindings.set(kernel.input, input);
    bindings.set(kernel.output, output);
    check(executor.dispatch(bindings, count));

    for (auto i = 0; i < count; ++i)
        check(output[i] == input[i / groupSize * groupSize] + input[i]);
};

auto tBarrierFunction = test("Barrier/aFunctionBarriersAndLoadsUniformly") = []
{
    auto kernel = BarrierFunctionKernel {};
    const auto& graph = kernel.graph();
    const auto& settle = graph.function(0);

    check(settle.usesSharedMemory && !settle.isPure);
    check(graph.isCalledAsStatement(0));

    auto metal = emitMetal(graph);
    auto hlsl = emitHlsl(graph);
    auto glsl = emitGlsl(graph);
    auto wgsl = emitWgsl(graph);

    check(metal == barrierFunctionMetal, metal);
    check(hlsl == barrierFunctionHlsl, hlsl);
    check(glsl == barrierFunctionGlsl, glsl);
    check(wgsl == barrierFunctionWgsl, wgsl);

    for (const auto& source: {metal, hlsl, glsl, wgsl})
        check(occurrences(source, "* 3.0") == 2, source);

    expectGlslCompiles(graph);
};

auto tBarrierFunctionRuns =
    test("Barrier/aFunctionBarriersAndLoadsUniformly/runs") = []
{
    constexpr auto count = 2 * groupSize;

    auto kernel = BarrierFunctionKernel {};
    auto executor = CpuCompute::Executor {kernel.graph()};
    expectPlans(executor);

    auto input = barrierRunInput(count);
    auto source = filled(count, 0.f);
    auto before = filled(count, 0.f);
    auto after = filled(count, 0.f);

    auto bindings = CpuCompute::Bindings {};
    bindings.set(kernel.input, input);
    bindings.set(kernel.source, source);
    bindings.set(kernel.before, before);
    bindings.set(kernel.after, after);
    check(executor.dispatch(bindings, count));

    for (auto i = 0; i < count; ++i)
    {
        auto own = input[i] * 2.f * 3.f + 1.f;
        auto first = input[i / groupSize * groupSize];

        check(before[i] == own);
        check(after[i] == own + first + own + input[i ^ 1] * 2.f);
    }
};
} // namespace BarrierCodegenTests
