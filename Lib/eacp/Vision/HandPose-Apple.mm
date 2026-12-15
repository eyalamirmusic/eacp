#import <Vision/Vision.h>

#include "HandPoseNative.h"

#include <eacp/Camera/Camera.h>
#include <eacp/Core/Apple/CFRef.h>
#include <eacp/Core/ObjC/AutoReleasePool.h>
#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/ObjC/Strings.h>
#include <eacp/Graphics/Image/Image.h>

#include <algorithm>

// macOS and iOS: Vision's VNDetectHumanHandPoseRequest, run synchronously on
// the calling thread (HandPose.cpp puts it on a pool thread). The image is
// handed to Vision as it is stored (orientation up); Vision's bottom-left
// origin is flipped to eacp's top-left here, and HandPose.cpp turns a rotated
// camera frame upright. MRC throughout, like the rest of eacp's Objective-C.

namespace eacp::Vision::Native
{
namespace
{
using PixelBuffer = CFRef<CVPixelBufferRef>;

// Vision's names, in HandJoint (MediaPipe) order.
const Array<VNHumanHandPoseObservationJointName, handJointCount>& visionJointNames()
{
    static const auto names = Array<VNHumanHandPoseObservationJointName,
                                    handJointCount> {
        VNHumanHandPoseObservationJointNameWrist,
        VNHumanHandPoseObservationJointNameThumbCMC,
        VNHumanHandPoseObservationJointNameThumbMP,
        VNHumanHandPoseObservationJointNameThumbIP,
        VNHumanHandPoseObservationJointNameThumbTip,
        VNHumanHandPoseObservationJointNameIndexMCP,
        VNHumanHandPoseObservationJointNameIndexPIP,
        VNHumanHandPoseObservationJointNameIndexDIP,
        VNHumanHandPoseObservationJointNameIndexTip,
        VNHumanHandPoseObservationJointNameMiddleMCP,
        VNHumanHandPoseObservationJointNameMiddlePIP,
        VNHumanHandPoseObservationJointNameMiddleDIP,
        VNHumanHandPoseObservationJointNameMiddleTip,
        VNHumanHandPoseObservationJointNameRingMCP,
        VNHumanHandPoseObservationJointNameRingPIP,
        VNHumanHandPoseObservationJointNameRingDIP,
        VNHumanHandPoseObservationJointNameRingTip,
        VNHumanHandPoseObservationJointNameLittleMCP,
        VNHumanHandPoseObservationJointNameLittlePIP,
        VNHumanHandPoseObservationJointNameLittleDIP,
        VNHumanHandPoseObservationJointNameLittleTip,
    };

    return names;
}

Chirality chiralityOf(VNHumanHandPoseObservation* observation)
{
    if (@available(macOS 12.0, iOS 15.0, *))
    {
        switch (observation.chirality)
        {
            case VNChiralityLeft:
                return Chirality::left;
            case VNChiralityRight:
                return Chirality::right;
            default:
                return Chirality::unknown;
        }
    }

    return Chirality::unknown;
}

Hand handFrom(VNHumanHandPoseObservation* observation)
{
    auto hand = Hand {};
    hand.chirality = chiralityOf(observation);
    hand.confidence = observation.confidence;

    const auto& names = visionJointNames();

    for (auto index = 0; index < handJointCount; ++index)
    {
        NSError* error = nil;
        auto* point = [observation recognizedPointForJointName:names[index]
                                                         error:&error];

        if (point == nil || point.confidence <= 0.0f)
            continue;

        auto& joint = hand.joints[index];
        joint.confidence = point.confidence;
        joint.position = fromBottomLeftOrigin(
            {(float) point.location.x, (float) point.location.y});
    }

    return hand;
}

HandPoseResult perform(VNImageRequestHandler* handler,
                       const HandPoseOptions& options,
                       int width,
                       int height)
{
    auto result = HandPoseResult {};
    result.isSupported = true;
    result.imageWidth = width;
    result.imageHeight = height;

    auto request = ObjC::Ptr<VNDetectHumanHandPoseRequest> {
        [[VNDetectHumanHandPoseRequest alloc] init]};
    request.get().maximumHandCount = (NSUInteger) std::max(1, options.maxHands);

    NSError* error = nil;

    if (![handler performRequests:@[request.get()] error:&error])
    {
        result.error = Strings::toStdString(error);
        return result;
    }

    for (VNHumanHandPoseObservation* observation in request.get().results)
        result.hands.add(handFrom(observation));

    return result;
}

HandPoseResult detectInPixelBuffer(CVPixelBufferRef buffer,
                                   const HandPoseOptions& options)
{
    ObjC::AutoReleasePool pool;

    auto handler = ObjC::Ptr<VNImageRequestHandler> {[[VNImageRequestHandler alloc]
        initWithCVPixelBuffer:buffer
                  orientation:kCGImagePropertyOrientationUp
                      options:@ {}]};

    return perform(handler.get(),
                   options,
                   (int) CVPixelBufferGetWidth(buffer),
                   (int) CVPixelBufferGetHeight(buffer));
}

HandPoseResult failedWith(const std::string& why)
{
    auto result = HandPoseResult {};
    result.isSupported = true;
    result.error = why;
    return result;
}

// A CGImage over the Image's own pixels, valid while the Image is. Alpha is
// skipped: hands are found in the colour.
CFRef<CGImageRef> wrapAsCGImage(const Graphics::Image& image)
{
    const auto& pixels = image.pixels();
    auto byteCount = (std::size_t) pixels.size();

    auto provider = CFRef<CGDataProviderRef> {
        CGDataProviderCreateWithData(nullptr, pixels.data(), byteCount, nullptr)};
    auto colorSpace = CFRef<CGColorSpaceRef> {CGColorSpaceCreateDeviceRGB()};
    auto bitmapInfo = (CGBitmapInfo) kCGImageAlphaNoneSkipLast
                      | (CGBitmapInfo) kCGBitmapByteOrder32Big;

    return CFRef<CGImageRef> {CGImageCreate((std::size_t) image.width(),
                                            (std::size_t) image.height(),
                                            8,
                                            32,
                                            (std::size_t) image.width() * 4,
                                            colorSpace,
                                            bitmapInfo,
                                            provider,
                                            nullptr,
                                            false,
                                            kCGRenderingIntentDefault)};
}
} // namespace

bool isAvailable()
{
    return true;
}

PendingDetection prepare(const Cameras::CameraFrame& frame)
{
    auto* native = (CVPixelBufferRef) frame.nativeBuffer();

    if (native == nullptr)
        return [](const HandPoseOptions&)
        { return failedWith("the camera frame has no pixel buffer"); };

    auto buffer =
        std::make_shared<PixelBuffer>((CVPixelBufferRef) CFRetain(native));

    return [buffer](const HandPoseOptions& options)
    { return detectInPixelBuffer(buffer->get(), options); };
}

HandPoseResult detect(const Graphics::Image& image, const HandPoseOptions& options)
{
    if (!image.isValid() || image.isEmpty())
        return failedWith("the image is empty");

    ObjC::AutoReleasePool pool;

    auto cgImage = wrapAsCGImage(image);

    if (!cgImage)
        return failedWith("the image could not be wrapped for Vision");

    auto handler = ObjC::Ptr<VNImageRequestHandler> {[[VNImageRequestHandler alloc]
        initWithCGImage:cgImage
            orientation:kCGImagePropertyOrientationUp
                options:@ {}]};

    return perform(handler.get(), options, image.width(), image.height());
}
} // namespace eacp::Vision::Native
