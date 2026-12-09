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
    auto source = nativeComputeShaderSource("UnboundBufferSlot/unbound")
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
