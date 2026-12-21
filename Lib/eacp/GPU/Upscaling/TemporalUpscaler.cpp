#include "TemporalUpscaler.h"
#include "TemporalUpscalerBackend.h"

#include "../Device/Device.h"
#include "../Frame/Frame.h"

#include <eacp/Core/Utils/Logging.h>

namespace eacp::GPU
{
namespace
{
OwningPointer<TemporalUpscalerBackend>
    makeBackend(Device& device, const TemporalUpscalerDescriptor& descriptor)
{
    if (!device.usesUpscalerFallback())
    {
        auto native = makeNativeTemporalUpscaler(device, descriptor);

        if (native != nullptr && native->isValid())
            return native;

        LOG("eacp: the platform's temporal upscaler refused the descriptor; "
            "using the compute fallback");
    }

    return makeComputeTemporalUpscaler(device, descriptor);
}

bool hasSize(const Texture& texture, int width, int height)
{
    return texture.isValid() && texture.width() == width
           && texture.height() == height;
}

bool fitsDescriptor(const TemporalUpscalerDescriptor& descriptor,
                    const TemporalUpscaleInputs& inputs)
{
    auto inW = descriptor.inputWidth;
    auto inH = descriptor.inputHeight;

    return hasSize(inputs.colour, inW, inH) && hasSize(inputs.depth, inW, inH)
           && inputs.depth.hasSampleableDepth() && hasSize(inputs.motion, inW, inH)
           && hasSize(inputs.output, descriptor.outputWidth, descriptor.outputHeight)
           && inputs.output.isComputeWritable();
}
} // namespace

void* TemporalUpscalerBackend::recordingOf(Frame& frame)
{
    return frame.nativeRecording();
}

TemporalUpscaler::TemporalUpscaler(Device& device,
                                   const TemporalUpscalerDescriptor& descriptorToUse)
    : descriptor(descriptorToUse)
    , backend(makeBackend(device, descriptorToUse))
{
}

TemporalUpscaler::~TemporalUpscaler() = default;

TemporalUpscaler::TemporalUpscaler(TemporalUpscaler&&) noexcept = default;

TemporalUpscaler& TemporalUpscaler::operator=(TemporalUpscaler&&) noexcept = default;

bool TemporalUpscaler::isNative() const
{
    return backend != nullptr && backend->isNative();
}

bool TemporalUpscaler::isValid() const
{
    return backend != nullptr && backend->isValid();
}

const TemporalUpscalerDescriptor& TemporalUpscaler::getDescriptor() const
{
    return descriptor;
}

void TemporalUpscaler::encode(Frame& frame, const TemporalUpscaleInputs& inputs)
{
    if (!isValid())
        return;

    if (!fitsDescriptor(descriptor, inputs))
    {
        LOG("eacp: TemporalUpscaler::encode was handed textures that do not "
            "match its descriptor; nothing was upscaled");
        return;
    }

    backend->encode(frame, inputs);
}

void TemporalUpscaler::resetHistory()
{
    if (backend != nullptr)
        backend->resetHistory();
}
} // namespace eacp::GPU
