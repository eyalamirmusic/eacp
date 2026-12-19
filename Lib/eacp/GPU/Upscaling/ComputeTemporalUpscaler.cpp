#include "TemporalUpscaleKernels.h"
#include "TemporalUpscalerBackend.h"

#include "../Device/Device.h"
#include "../Frame/Frame.h"

#include <eacp/Core/Utils/Logging.h>

namespace eacp::GPU
{
namespace
{
TextureDescriptor describeHistory(const TemporalUpscalerDescriptor& descriptor)
{
    return {.width = descriptor.outputWidth,
            .height = descriptor.outputHeight,
            .format = TextureFormat::RGBA16Float,
            .computeWrite = true};
}

TemporalUpscale::Kernels* kernelsFor(Device& device)
{
    auto& kernels = device.perDevice<TemporalUpscale::Kernels>();
    kernels.prepareOnce(device);

    if (!kernels.isValid())
    {
        LOG("eacp: the temporal upscaler's compute kernels did not compile on "
            "this device; nothing will be upscaled");
        return nullptr;
    }

    return &kernels;
}

bool fitsFallback(const TemporalUpscalerDescriptor& descriptor)
{
    return descriptor.inputWidth > 0 && descriptor.inputHeight > 0
           && descriptor.outputWidth > 0 && descriptor.outputHeight > 0
           && descriptor.output == TextureFormat::RGBA16Float;
}

class ComputeTemporalUpscaler final : public TemporalUpscalerBackend
{
public:
    ComputeTemporalUpscaler(Device& device,
                            const TemporalUpscalerDescriptor& descriptorToUse)
        : descriptor(descriptorToUse)
    {
        if (!fitsFallback(descriptor))
        {
            LOG("eacp: the temporal upscaler's compute fallback needs nonzero "
                "sizes and an RGBA16Float output");
            return;
        }

        kernels = kernelsFor(device);

        if (kernels == nullptr)
            return;

        for (auto index = 0; index < 2; ++index)
            histories.create(device.makeTexture(describeHistory(descriptor)));
    }

    bool isNative() const override { return false; }

    bool isValid() const override
    {
        return kernels != nullptr && histories.size() == 2 && histories[0].isValid()
               && histories[1].isValid();
    }

    void encode(Frame& frame, const TemporalUpscaleInputs& inputs) override
    {
        auto& previous = histories[current];
        auto& next = histories[1 - current];
        auto hasHistory = historyValid && !inputs.resetHistory;

        auto& resolve = kernels->resolve;
        resolve.colour = inputs.colour;
        resolve.depth = inputs.depth;
        resolve.motion = inputs.motion;
        resolve.history = previous;
        resolve.output = inputs.output;
        resolve.nextHistory = next;
        resolve.inputSize = sizeOf(descriptor.inputWidth, descriptor.inputHeight);
        resolve.outputSize = sizeOf(descriptor.outputWidth, descriptor.outputHeight);
        resolve.jitter = Array {inputs.jitter.x, inputs.jitter.y};
        resolve.motionScale = Array {inputs.motionScale.x, inputs.motionScale.y};
        resolve.preExposure = inputs.preExposure > 0.f ? inputs.preExposure : 1.f;
        resolve.historyWeight = hasHistory ? 1.f : 0.f;
        resolve.depthSign = descriptor.reversedDepth ? -1.f : 1.f;

        {
            auto pass = frame.beginCompute("TemporalUpscaler");
            pass.dispatch(resolve, descriptor.outputWidth, descriptor.outputHeight);
        }

        current = 1 - current;
        historyValid = true;
    }

    void resetHistory() override { historyValid = false; }

private:
    static Array<float, 2> sizeOf(int width, int height)
    {
        return {(float) width, (float) height};
    }

    TemporalUpscalerDescriptor descriptor;
    TemporalUpscale::Kernels* kernels = nullptr;
    Vector<Texture> histories;
    int current = 0;
    bool historyValid = false;
};
} // namespace

OwningPointer<TemporalUpscalerBackend>
    makeComputeTemporalUpscaler(Device& device,
                                const TemporalUpscalerDescriptor& descriptor)
{
    return makeOwned<ComputeTemporalUpscaler>(device, descriptor);
}
} // namespace eacp::GPU
