#include "Common.h"

#include <cstdint>

// A kernel declaring storage buffers the app never binds, one input and one
// output, must still run and write its bound output. On D3D12 those slots are
// root descriptors the backend has to fill itself: the Parallels host command
// parser kills the process over an unset one.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace UnboundBufferSlotTests
{
namespace
{
constexpr auto count = 100;
constexpr auto scale = 3.f;

const char* hlslKernel = R"(
StructuredBuffer<float> source : register(t0);
RWStructuredBuffer<float> target : register(u1);
StructuredBuffer<float> neverBound : register(t2);
RWStructuredBuffer<float> neverBoundOutput : register(u3);
cbuffer Params : register(b0) { float scale; uint count; };

[numthreads(64, 1, 1)]
void computeMain(uint3 gid : SV_DispatchThreadID)
{
    if (gid.x >= count) return;
    target[gid.x] = source[gid.x] * scale;
}
)";

const char* mslKernel = R"(
#include <metal_stdlib>
using namespace metal;

struct Params { float scale; uint count; };

kernel void computeMain(device const float* source [[buffer(0)]],
                        device float* target [[buffer(1)]],
                        device const float* neverBound [[buffer(2)]],
                        device float* neverBoundOutput [[buffer(3)]],
                        constant Params& params [[buffer(16)]],
                        uint gid [[thread_position_in_grid]])
{
    if (gid >= params.count) return;
    target[gid] = source[gid] * params.scale;
}
)";

const char* glslKernel = R"(#version 450

layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

layout(std140, set = 0, binding = 16) uniform Params
{
    float scale;
    uint count;
} params;

layout(std430, set = 0, binding = 0) readonly buffer Source { float sourceValues[]; };
layout(std430, set = 0, binding = 1) buffer Target { float targetValues[]; };
layout(std430, set = 0, binding = 2) readonly buffer NeverBound { float neverBound[]; };
layout(std430, set = 0, binding = 3) buffer NeverBoundOutput { float neverBoundOutput[]; };

void main()
{
    uint gid = gl_GlobalInvocationID.x;

    if (gid >= params.count)
        return;

    targetValues[gid] = sourceValues[gid] * params.scale;
}
)";

static_assert(vulkanComputeUniformBinding == 16);

struct Params
{
    float scale;
    std::uint32_t count;
};

Buffer makeFilled(float first, float step)
{
    auto values = Vector<float> {};

    for (auto i = 0; i < count; ++i)
        values.add(first + step * (float) i);

    return Buffer {Device::shared(),
                   values.data(),
                   (std::int64_t) sizeof(float) * count,
                   BufferUsage::Storage};
}

ComputePipeline makePipeline()
{
    auto source = nativeComputeShaderSource(mslKernel, hlslKernel, glslKernel)
                      .withCompute("computeMain");
    auto library = Device::shared().makeShaderLibrary(source);

    return Device::shared().makeComputePipeline(library);
}

Vector<float> runWithOnlyTheUsedSlotsBound()
{
    auto pipeline = makePipeline();
    auto source = makeFilled(1.f, 1.f);
    auto target = makeFilled(-1.f, 0.f);

    auto commands = Device::shared().makeCommandBuffer();

    {
        auto pass = commands.beginCompute();
        pass.setPipeline(pipeline);
        pass.setInputBuffer(source, 0);
        pass.setOutputBuffer(target, 1);
        pass.setUniform(Params {scale, (std::uint32_t) count});

        pass.dispatch(count);
    }

    commands.commit();

    auto values = Vector<float> {};
    values.resize(count);
    target.read(values.data(), (std::int64_t) sizeof(float) * count);

    return values;
}

bool matchesExpected(const Vector<float>& values)
{
    for (auto i = 0; i < count; ++i)
    {
        if (values[i] != (1.f + (float) i) * scale)
            return false;
    }

    return true;
}
} // namespace

auto tUnboundSlots =
    test("UnboundBufferSlots/kernelRunsWithDeclaredSlotsUnbound") = []
{
    if (!Device::shared().isValid())
        return;

    check(matchesExpected(runWithOnlyTheUsedSlotsBound()));
};
} // namespace UnboundBufferSlotTests
