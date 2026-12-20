#import <Metal/Metal.h>

#include "MetalFX-Apple.h"
#include "TemporalUpscalerBackend.h"

#include "../Device/Device.h"
#include "../Frame/Frame.h"

#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/Utils/Logging.h>

#include <dlfcn.h>

namespace eacp::GPU
{
Class metalFXTemporalScalerDescriptorClass()
{
    static auto* descriptorClass = []() -> Class
    {
        if (dlopen("/System/Library/Frameworks/MetalFX.framework/MetalFX",
                   RTLD_LAZY | RTLD_LOCAL)
            == nullptr)
            return nil;

        return NSClassFromString(@"MTLFXTemporalScalerDescriptor");
    }();

    return descriptorClass;
}

#if EACP_HAS_METALFX
MTLPixelFormat metalTextureFormat(TextureFormat format);

namespace
{
id<MTLTexture> metalTexture(void* native)
{
    return (__bridge id<MTLTexture>) native;
}

id<MTLTexture> depthOf(const Texture& texture)
{
    if (auto* resolved = texture.nativeResolvedDepthTexture())
        return metalTexture(resolved);

    return metalTexture(texture.nativeDepthTexture());
}

bool hasUsage(id<MTLTexture> texture, MTLTextureUsage usage)
{
    return texture != nil && (texture.usage & usage) == usage;
}

class API_AVAILABLE(macos(13.0), ios(16.0)) MetalFXTemporalUpscaler final : public TemporalUpscalerBackend
{
public:
    MetalFXTemporalUpscaler(id<MTLDevice> deviceToUse,
                            const TemporalUpscalerDescriptor& descriptorToUse)
        : device(deviceToUse)
        , descriptor(descriptorToUse)
    {
        makeScaler(MTLPixelFormatDepth32Float);
    }

    bool isNative() const override { return true; }

    bool isValid() const override { return scaler.get() != nil; }

    void encode(Frame& frame, const TemporalUpscaleInputs& inputs) override
    {
        auto commandBuffer = (__bridge id<MTLCommandBuffer>) recordingOf(frame);
        auto colour = metalTexture(inputs.colour.nativeTexture());
        auto depth = depthOf(inputs.depth);
        auto motion = metalTexture(inputs.motion.nativeTexture());
        auto output = metalTexture(inputs.output.nativeTexture());

        if (commandBuffer == nil || depth == nil || output == nil)
            return;

        if (depth.pixelFormat != scaler.get().depthTextureFormat)
            makeScaler(depth.pixelFormat);

        if (!isValid() || !readsInputs(colour, depth, motion))
            return;

        auto target = writableOutput(output);

        if (target == nil)
            return;

        auto* temporal = scaler.get();
        temporal.colorTexture = colour;
        temporal.depthTexture = depth;
        temporal.motionTexture = motion;
        temporal.outputTexture = target;
        temporal.jitterOffsetX = inputs.jitter.x;
        temporal.jitterOffsetY = inputs.jitter.y;
        temporal.motionVectorScaleX =
            inputs.motionScale.x * (float) descriptor.inputWidth;
        temporal.motionVectorScaleY =
            inputs.motionScale.y * (float) descriptor.inputHeight;
        temporal.reset = inputs.resetHistory || historyReset;
        temporal.depthReversed = descriptor.reversedDepth;
        temporal.preExposure = inputs.preExposure > 0.f ? inputs.preExposure : 1.f;
        [temporal encodeToCommandBuffer:commandBuffer];

        if (target != output)
            copyToOutput(commandBuffer, target, output);

        historyReset = false;
    }

    void resetHistory() override { historyReset = true; }

private:
    void makeScaler(MTLPixelFormat depthFormat)
    {
        scaler.release();
        stagedOutput.release();

        auto* scalerDescriptor = (MTLFXTemporalScalerDescriptor*) [
            [metalFXTemporalScalerDescriptorClass() alloc] init];
        scalerDescriptor.colorTextureFormat = metalTextureFormat(descriptor.colour);
        scalerDescriptor.depthTextureFormat = depthFormat;
        scalerDescriptor.motionTextureFormat = metalTextureFormat(descriptor.motion);
        scalerDescriptor.outputTextureFormat = metalTextureFormat(descriptor.output);
        scalerDescriptor.inputWidth = (NSUInteger) descriptor.inputWidth;
        scalerDescriptor.inputHeight = (NSUInteger) descriptor.inputHeight;
        scalerDescriptor.outputWidth = (NSUInteger) descriptor.outputWidth;
        scalerDescriptor.outputHeight = (NSUInteger) descriptor.outputHeight;
        scalerDescriptor.autoExposureEnabled = NO;
        scalerDescriptor.inputContentPropertiesEnabled = NO;

        scaler = [scalerDescriptor newTemporalScalerWithDevice:device];
        [scalerDescriptor release];
        historyReset = true;
    }

    bool readsInputs(id<MTLTexture> colour, id<MTLTexture> depth, id<MTLTexture> motion)
    {
        auto* temporal = scaler.get();

        if (hasUsage(colour, temporal.colorTextureUsage)
            && hasUsage(depth, temporal.depthTextureUsage)
            && hasUsage(motion, temporal.motionTextureUsage))
            return true;

        LOG("eacp: MetalFX cannot read the upscaler's inputs; skipping the frame");
        return false;
    }

    // MetalFX writes its output as a render target; eacp's compute-writable
    // textures are not, so it writes a private texture copied into the output.
    id<MTLTexture> writableOutput(id<MTLTexture> output)
    {
        auto usage = scaler.get().outputTextureUsage;

        if (hasUsage(output, usage) && output.storageMode == MTLStorageModePrivate)
            return output;

        if (stagedOutput.get() == nil)
        {
            auto* textureDescriptor = [MTLTextureDescriptor
                texture2DDescriptorWithPixelFormat:output.pixelFormat
                                             width:output.width
                                            height:output.height
                                         mipmapped:NO];
            textureDescriptor.usage = usage;
            textureDescriptor.storageMode = MTLStorageModePrivate;
            stagedOutput = [device newTextureWithDescriptor:textureDescriptor];
        }

        return stagedOutput.get();
    }

    static void copyToOutput(id<MTLCommandBuffer> commandBuffer,
                             id<MTLTexture> from,
                             id<MTLTexture> to)
    {
        auto blit = [commandBuffer blitCommandEncoder];
        [blit copyFromTexture:from toTexture:to];
        [blit endEncoding];
    }

    id<MTLDevice> device;
    TemporalUpscalerDescriptor descriptor;
    ObjC::Ptr<NSObject<MTLFXTemporalScaler>> scaler;
    ObjC::Ptr<NSObject<MTLTexture>> stagedOutput;
    bool historyReset = true;
};
} // namespace

OwningPointer<TemporalUpscalerBackend>
    makeNativeTemporalUpscaler(Device& device,
                               const TemporalUpscalerDescriptor& descriptor)
{
    if (!device.supportsNativeUpscaling())
        return {};

    if (@available(macOS 13.0, iOS 16.0, *))
    {
        auto metalDevice = (__bridge id<MTLDevice>) device.nativeDevice();
        return makeOwned<MetalFXTemporalUpscaler>(metalDevice, descriptor);
    }

    return {};
}
#else
OwningPointer<TemporalUpscalerBackend>
    makeNativeTemporalUpscaler(Device&, const TemporalUpscalerDescriptor&)
{
    return {};
}
#endif
} // namespace eacp::GPU
