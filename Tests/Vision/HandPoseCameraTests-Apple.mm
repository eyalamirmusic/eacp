#import <CoreVideo/CoreVideo.h>

#include "Common.h"

#include <eacp/Camera/Camera.h>
#include <eacp/Core/Apple/CFRef.h>
#include <eacp/Core/Apple/PixelBufferLock.h>

#include <cstring>

// The camera path end to end through Vision: a CVPixelBuffer in a CameraFrame,
// as Camera's frame callback hands one over, retained past the call and
// detected on a pool thread.
namespace HandPoseCameraTests
{
CFRef<CVPixelBufferRef> makeGreyBuffer(int width, int height)
{
    CVPixelBufferRef buffer = nullptr;
    CVPixelBufferCreate(
        nullptr, width, height, kCVPixelFormatType_32BGRA, nullptr, &buffer);

    auto owned = CFRef<CVPixelBufferRef> {buffer};

    {
        auto lock = Apple::PixelBufferLock {owned};
        auto bytes = CVPixelBufferGetBytesPerRow(owned) * (std::size_t) height;
        std::memset(lock.baseAddress(), 128, bytes);
    }

    return owned;
}

auto tFrame = test("HandPose/cameraFrameTurnsUpright") = []
{
    auto buffer = makeGreyBuffer(320, 240);
    auto results = Vector<HandPoseResult> {};

    auto detector = HandPoseDetector {};
    detector.onResult = [&](const HandPoseResult& result) { results.add(result); };

    {
        auto lock = Apple::lockForReading(buffer);
        auto frame = Cameras::CameraFrame(320,
                                          240,
                                          Cameras::PixelFormat::BGRA8,
                                          (int) CVPixelBufferGetBytesPerRow(buffer),
                                          1.5,
                                          (const std::uint8_t*) lock.baseAddress(),
                                          buffer.get(),
                                          90);
        check(detector.process(frame));
    }

    check(Threads::runEventLoopUntil([&] { return !results.empty(); },
                                     Time::MS {10000}));

    const auto& result = results[0];
    check(result.isSupported);
    check(result.error.empty());
    check(result.hands.empty());
    check(result.imageWidth == 240);
    check(result.imageHeight == 320);
    check(Maths::nearlyEqual(result.timestampSeconds, 1.5));
};

auto tNoBuffer = test("HandPose/cameraFrameWithoutBufferIsAnError") = []
{
    auto results = Vector<HandPoseResult> {};

    auto detector = HandPoseDetector {};
    detector.onResult = [&](const HandPoseResult& result) { results.add(result); };

    auto frame = Cameras::CameraFrame(
        2, 2, Cameras::PixelFormat::BGRA8, 8, 0.0, nullptr, nullptr);
    check(detector.process(frame));

    check(Threads::runEventLoopUntil([&] { return !results.empty(); },
                                     Time::MS {10000}));
    check(!results[0].error.empty());
};
} // namespace HandPoseCameraTests
