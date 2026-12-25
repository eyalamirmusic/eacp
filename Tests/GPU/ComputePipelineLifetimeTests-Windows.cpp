#include "CommandBufferCommon.h"

#include <eacp/GPU/Windows/D3D12Context.h>

#include <optional>

// A compute pipeline destroyed before the GPU has run the work that bound it.
// The queue is held on a fence the case signals, so the work is still pending
// however fast the adapter is, and the case keeps a reference of its own, so
// the pipeline state's count can be read whoever else let go. Self-skips
// without a device.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace ComputePipelineLifetimeTests
{
namespace
{
constexpr auto elementCount = 1 << 12;

using PipelineState = winrt::com_ptr<ID3D12PipelineState>;

// Holds back everything submitted to the queue after it, until released.
class QueueHold
{
public:
    explicit QueueHold(D3D12Context& context)
    {
        const auto created = context.getDevice()->CreateFence(
            0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), fence.put_void());

        holding = SUCCEEDED(created)
                  && SUCCEEDED(context.getQueue()->Wait(fence.get(), 1));
    }

    ~QueueHold() { release(); }

    QueueHold(const QueueHold&) = delete;
    QueueHold& operator=(const QueueHold&) = delete;

    bool isHolding() const { return holding; }

    void release()
    {
        if (holding)
            fence->Signal(1);

        holding = false;
    }

private:
    winrt::com_ptr<ID3D12Fence> fence;
    bool holding = false;
};

PipelineState pipelineStateOf(const ComputeProgram& kernel)
{
    auto state = PipelineState {};
    state.copy_from(
        static_cast<ID3D12PipelineState*>(kernel.pipeline().nativeState()));
    return state;
}

int referencesTo(const PipelineState& state)
{
    state->AddRef();
    return (int) state->Release();
}

// Retired objects are let go of when a recording opens.
void openAndSubmitEmptyRecording(Device& device)
{
    auto commands = device.makeCommandBuffer();
    commands.submit();
}

enum class Destroyed
{
    BeforeSubmit,
    AfterSubmit
};

void checkStateOutlivesItsWork(Destroyed when)
{
    auto device = Device();

    if (!device.isValid())
        return;

    auto& context = getD3D12Context(device);
    auto output = device.makeBuffer((int) sizeof(float) * elementCount);

    auto kernel = std::optional<HalfRampKernel>();
    kernel.emplace();
    kernel->output = output;
    kernel->prepare(device);
    check(kernel->isValid());

    if (!kernel->isValid())
        return;

    const auto state = pipelineStateOf(*kernel);

    auto hold = QueueHold {context};
    check(hold.isHolding());

    auto commands = device.makeCommandBuffer();

    {
        auto pass = commands.beginCompute();
        pass.dispatch(*kernel, elementCount);
    }

    if (when == Destroyed::AfterSubmit)
        commands.submit();

    const auto whileOwned = referencesTo(state);
    kernel.reset();
    check(referencesTo(state) == whileOwned);

    if (when == Destroyed::BeforeSubmit)
        commands.submit();

    openAndSubmitEmptyRecording(device);
    check(!commands.isComplete());
    check(referencesTo(state) == whileOwned);

    hold.release();
    context.waitIdle();

    auto values = Vector<float>(elementCount);
    commands.read(output, values.data(), (int) sizeof(float) * elementCount);

    for (auto i = 0; i < elementCount; ++i)
        check(values[i] == (float) i * 0.5f);

    openAndSubmitEmptyRecording(device);
    check(referencesTo(state) < whileOwned);
}
} // namespace

auto tDestroyedAfterSubmit =
    test("ComputePipelineLifetime/destroyedAfterSubmitOutlivesItsWork") = []
{ checkStateOutlivesItsWork(Destroyed::AfterSubmit); };

auto tDestroyedBeforeSubmit =
    test("ComputePipelineLifetime/destroyedBeforeSubmitOutlivesItsWork") = []
{ checkStateOutlivesItsWork(Destroyed::BeforeSubmit); };
} // namespace ComputePipelineLifetimeTests
