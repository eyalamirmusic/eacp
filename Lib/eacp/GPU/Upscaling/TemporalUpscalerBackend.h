#pragma once

#include "TemporalUpscaler.h"

namespace eacp::GPU
{
// One path a TemporalUpscaler runs on: the platform's, or the compute fallback.
class TemporalUpscalerBackend
{
public:
    virtual ~TemporalUpscalerBackend() = default;

    virtual bool isNative() const = 0;
    virtual bool isValid() const = 0;
    virtual void encode(Frame& frame, const TemporalUpscaleInputs& inputs) = 0;
    virtual void resetHistory() = 0;

protected:
    // What Frame::nativeRecording hands out, for a platform's upscaler to
    // record into with no pass open.
    static void* recordingOf(Frame& frame);
};

// The platform's upscaler, or null where it has none or cannot take the
// descriptor. Only asked where Device::usesUpscalerFallback() is false.
OwningPointer<TemporalUpscalerBackend>
    makeNativeTemporalUpscaler(Device& device,
                               const TemporalUpscalerDescriptor& descriptor);

OwningPointer<TemporalUpscalerBackend>
    makeComputeTemporalUpscaler(Device& device,
                                const TemporalUpscalerDescriptor& descriptor);
} // namespace eacp::GPU
