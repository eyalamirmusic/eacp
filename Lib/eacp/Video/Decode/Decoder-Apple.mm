#import <AVFoundation/AVFoundation.h>

#include "Decoder.h"

#include "FrameImage.h"

#include <eacp/Core/Apple/PixelBufferLock.h>
#include <eacp/Core/ObjC/CFRef.h>
#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/ObjC/Strings.h>

#include <algorithm>
#include <cmath>

namespace eacp::Video
{
namespace
{
constexpr auto seekTimescale = 600;

int rotationFromTransform(CGAffineTransform transform)
{
    auto degrees = (int) std::lround(std::atan2(transform.b, transform.a) * 180.0
                                     / M_PI);
    return ((degrees % 360) + 360) % 360;
}

// Blocks; safe on any thread, the main one included.
API_AVAILABLE(macos(12.0), ios(15.0))
AVAssetTrack* awaitFirstVideoTrack(AVURLAsset* asset)
{
    __block AVAssetTrack* found = nil;
    auto* ready = dispatch_semaphore_create(0);

    [asset loadTracksWithMediaType:AVMediaTypeVideo
                 completionHandler:^(NSArray<AVAssetTrack*>* tracks, NSError*)
    {
        found = [tracks firstObject];
        dispatch_semaphore_signal(ready);
    }];

    dispatch_semaphore_wait(ready, DISPATCH_TIME_FOREVER);
    dispatch_release(ready);

    return found;
}

AVAssetTrack* firstVideoTrack(AVURLAsset* asset)
{
#if (defined(__MAC_OS_X_VERSION_MIN_REQUIRED) && __MAC_OS_X_VERSION_MIN_REQUIRED < 120000) \
    || (defined(__IPHONE_OS_VERSION_MIN_REQUIRED) && __IPHONE_OS_VERSION_MIN_REQUIRED < 150000)
    if (@available(macOS 12.0, iOS 15.0, *))
        return awaitFirstVideoTrack(asset);

    return [[asset tracksWithMediaType:AVMediaTypeVideo] firstObject];
#else
    return awaitFirstVideoTrack(asset);
#endif
}
} // namespace

struct AppleDecoder final : Decoder
{
    bool open(const FilePath& path) override
    {
        auto* url = [NSURL fileURLWithPath:Strings::toNSString(path.str())];
        auto* urlAsset = [AVURLAsset URLAssetWithURL:url options:nil];

        if (urlAsset == nil)
            return false;

        auto* videoTrack = firstVideoTrack(urlAsset);

        if (videoTrack == nil)
            return false;

        asset.reset(urlAsset);
        track.reset(videoTrack);

        auto size = track.get().naturalSize;
        videoInfo.width = (int) std::lround(size.width);
        videoInfo.height = (int) std::lround(size.height);
        videoInfo.duration = CMTimeGetSeconds(urlAsset.duration);
        videoInfo.frameRate = track.get().nominalFrameRate;
        videoInfo.rotationDegrees =
            rotationFromTransform(track.get().preferredTransform);

        if (!std::isfinite(videoInfo.duration) || videoInfo.duration < 0.0)
            videoInfo.duration = 0.0;

        return startReading(kCMTimeZero);
    }

    VideoInfo info() const override { return videoInfo; }

    bool nextFrame(VideoFrame& out) override
    {
        if (!output)
            return false;

        auto sample = CFRef<CMSampleBufferRef> {[output.get() copyNextSampleBuffer]};

        if (!sample)
            return false;

        auto pixelBuffer = CMSampleBufferGetImageBuffer(sample);

        if (pixelBuffer == nullptr)
            return false;

        auto frameInfo = FrameInfo {};
        frameInfo.width = (int) CVPixelBufferGetWidth(pixelBuffer);
        frameInfo.height = (int) CVPixelBufferGetHeight(pixelBuffer);
        frameInfo.bytesPerRow = (int) CVPixelBufferGetBytesPerRow(pixelBuffer);
        frameInfo.seconds = secondsOf(CMSampleBufferGetPresentationTimeStamp(sample));
        frameInfo.duration = secondsOf(CMSampleBufferGetOutputDuration(sample));

        if (frameInfo.duration <= 0.0 && videoInfo.frameRate > 0.0)
            frameInfo.duration = 1.0 / videoInfo.frameRate;

        // Released by the last VideoFrame sharing it.
        CFRetain(pixelBuffer);
        out = VideoFrame::fromNativeBuffer(pixelBuffer,
                                           [](void* buffer) { CFRelease(buffer); },
                                           frameInfo);

        return true;
    }

    void seek(double seconds, SeekMode) override
    {
        if (reader)
            [reader.get() cancelReading];

        startReading(CMTimeMakeWithSeconds(std::max(0.0, seconds), seekTimescale));
    }

private:
    static double secondsOf(CMTime time)
    {
        if (!CMTIME_IS_VALID(time) || CMTIME_IS_INDEFINITE(time))
            return 0.0;

        auto value = CMTimeGetSeconds(time);
        return std::isfinite(value) ? value : 0.0;
    }

    bool startReading(CMTime from)
    {
        reader.release();
        output.release();

        NSError* error = nil;
        auto* newReader = [AVAssetReader assetReaderWithAsset:asset.get()
                                                        error:&error];

        if (newReader == nil)
            return false;

        newReader.timeRange = CMTimeRangeMake(from, kCMTimePositiveInfinity);

        NSDictionary* settings = @{
            (id) kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
            (id) kCVPixelBufferMetalCompatibilityKey : @YES,
            (id) kCVPixelBufferIOSurfacePropertiesKey : @ {}
        };

        auto* newOutput =
            [AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:track.get()
                                                       outputSettings:settings];

        if (newOutput == nil || ![newReader canAddOutput:newOutput])
            return false;

        newOutput.alwaysCopiesSampleData = NO;

        [newReader addOutput:newOutput];

        if (![newReader startReading])
            return false;

        reader.reset(newReader);
        output.reset(newOutput);
        return true;
    }

    ObjC::Ptr<AVURLAsset> asset;
    ObjC::Ptr<AVAssetTrack> track;
    ObjC::Ptr<AVAssetReader> reader;
    ObjC::Ptr<AVAssetReaderTrackOutput> output;
    VideoInfo videoInfo;
};

OwningPointer<Decoder> makeDecoder()
{
    return makeOwned<AppleDecoder>();
}

Graphics::Image nativeBufferToImage(void* buffer)
{
    auto pixelBuffer = (CVPixelBufferRef) buffer;

    if (pixelBuffer == nullptr)
        return {};

    if (CVPixelBufferGetPixelFormatType(pixelBuffer) != kCVPixelFormatType_32BGRA)
        return {};

    auto pixels = Apple::lockForReading(pixelBuffer);

    auto width = (int) CVPixelBufferGetWidth(pixelBuffer);
    auto height = (int) CVPixelBufferGetHeight(pixelBuffer);
    auto stride = (int) CVPixelBufferGetBytesPerRow(pixelBuffer);
    const auto* base = (const std::uint8_t*) pixels.baseAddress();

    auto image = Graphics::Image {};

    if (base != nullptr && width > 0 && height > 0)
    {
        image = Graphics::Image {width, height};

        for (auto y = 0; y < height; ++y)
        {
            const auto* row = base + y * stride;

            for (auto x = 0; x < width; ++x)
                image.set(x,
                          y,
                          Graphics::Color {(float) row[x * 4 + 2] / 255.0f,
                                           (float) row[x * 4 + 1] / 255.0f,
                                           (float) row[x * 4 + 0] / 255.0f,
                                           (float) row[x * 4 + 3] / 255.0f});
        }
    }

    return image;
}
} // namespace eacp::Video
