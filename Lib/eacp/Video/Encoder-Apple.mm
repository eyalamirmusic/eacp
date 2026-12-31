#import <AVFoundation/AVFoundation.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <VideoToolbox/VideoToolbox.h>

#include "Encoder-Apple.h"

#include <eacp/Core/Apple/PixelBufferLock.h>
#include <eacp/Core/ObjC/Strings.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/Graphics/Image/Image.h>
#include <eacp/Graphics/View/View.h>

#include <algorithm>
#include <cstdint>

namespace eacp::Video
{
namespace
{
NSString* fileTypeForPath(const FilePath& path)
{
    auto extension = Strings::toLower(path.extension());

    if (extension == ".mp4" || extension == "mp4")
        return AVFileTypeMPEG4;

    return AVFileTypeQuickTimeMovie;
}

bool isInSystemEncoderList(CMVideoCodecType codecType)
{
    CFArrayRef copied = nullptr;

    if (VTCopyVideoEncoderList(nullptr, &copied) != noErr)
        return false;

    auto encoders = CFRef<CFArrayRef> {copied};

    for (NSDictionary* encoder in (NSArray*) encoders.get())
    {
        NSNumber* type = encoder[(id) kVTVideoEncoderList_CodecType];

        if (type.unsignedIntValue == codecType)
            return true;
    }

    return false;
}

bool canWriteTo(const FilePath& path, VideoCodec codec)
{
    if (codec != VideoCodec::HevcWithAlpha)
        return true;

    if (!canEncode(codec))
    {
        LOG("Encoder: this system cannot write HEVC with alpha");
        return false;
    }

    if (fileTypeForPath(path) != AVFileTypeQuickTimeMovie)
    {
        LOG("Encoder: HEVC with alpha needs a .mov file");
        return false;
    }

    return true;
}

void tagAsPremultiplied(CVPixelBufferRef buffer)
{
    CVBufferSetAttachment(buffer,
                          kCVImageBufferAlphaChannelModeKey,
                          kCVImageBufferAlphaChannelMode_PremultipliedAlpha,
                          kCVAttachmentMode_ShouldPropagate);
}

CFRef<CVPixelBufferRef> makeMetalPixelBuffer(int width, int height)
{
    NSDictionary* attributes = @{
        (id) kCVPixelBufferMetalCompatibilityKey : @YES,
        (id) kCVPixelBufferIOSurfacePropertiesKey : @ {}
    };

    CVPixelBufferRef buffer = nullptr;
    CVPixelBufferCreate(nullptr,
                        (size_t) width,
                        (size_t) height,
                        kCVPixelFormatType_32BGRA,
                        (CFDictionaryRef) attributes,
                        &buffer);
    return {buffer};
}

CFRef<CVPixelBufferRef> encoderBufferFromPool(CVPixelBufferPoolRef bufferPool)
{
    CVPixelBufferRef buffer = nullptr;
    if (CVPixelBufferPoolCreatePixelBuffer(nullptr, bufferPool, &buffer)
        != kCVReturnSuccess)
        return {};

    return {buffer};
}

NSDictionary* h264Settings(const VideoSpec& spec)
{
    NSDictionary* compression = @{AVVideoAverageBitRateKey : @(spec.bitrate)};

    return @{
        AVVideoCodecKey : AVVideoCodecTypeH264,
        AVVideoWidthKey : @(spec.width),
        AVVideoHeightKey : @(spec.height),
        AVVideoCompressionPropertiesKey : compression
    };
}

NSDictionary* hevcWithAlphaSettings(const VideoSpec& spec)
{
    NSDictionary* compression = @{
        AVVideoAverageBitRateKey : @(spec.bitrate),
        (id) kVTCompressionPropertyKey_AlphaChannelMode :
            (id) kVTAlphaChannelMode_PremultipliedAlpha
    };

    NSDictionary* color = @{
        AVVideoColorPrimariesKey : AVVideoColorPrimaries_ITU_R_709_2,
        AVVideoTransferFunctionKey : AVVideoTransferFunction_ITU_R_709_2,
        AVVideoYCbCrMatrixKey : AVVideoYCbCrMatrix_ITU_R_709_2
    };

    return @{
        AVVideoCodecKey : AVVideoCodecTypeHEVCWithAlpha,
        AVVideoWidthKey : @(spec.width),
        AVVideoHeightKey : @(spec.height),
        AVVideoColorPropertiesKey : color,
        AVVideoCompressionPropertiesKey : compression
    };
}

AVAssetWriterInput* makeVideoInput(const VideoSpec& spec)
{
    auto* settings = spec.codec == VideoCodec::HevcWithAlpha
                         ? hevcWithAlphaSettings(spec)
                         : h264Settings(spec);

    auto* in = [[AVAssetWriterInput alloc] initWithMediaType:AVMediaTypeVideo
                                              outputSettings:settings];
    in.expectsMediaDataInRealTime = YES;
    return in;
}

AVAssetWriterInput* makeAudioInput(const AudioSpec& spec)
{
    NSDictionary* settings = @{
        AVFormatIDKey : @(kAudioFormatMPEG4AAC),
        AVSampleRateKey : @(spec.sampleRate),
        AVNumberOfChannelsKey : @(spec.numChannels),
        AVEncoderBitRateKey : @(audioBitrateFor(spec))
    };

    auto* in = [[AVAssetWriterInput alloc] initWithMediaType:AVMediaTypeAudio
                                              outputSettings:settings];
    in.expectsMediaDataInRealTime = YES;
    return in;
}

CMFormatDescriptionRef makeAudioFormat(const AudioSpec& spec)
{
    auto bytesPerFrame = (UInt32) (sizeof(float) * (std::size_t) spec.numChannels);

    auto description = AudioStreamBasicDescription {};
    description.mSampleRate = spec.sampleRate;
    description.mFormatID = kAudioFormatLinearPCM;
    description.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    description.mBytesPerPacket = bytesPerFrame;
    description.mFramesPerPacket = 1;
    description.mBytesPerFrame = bytesPerFrame;
    description.mChannelsPerFrame = (UInt32) spec.numChannels;
    description.mBitsPerChannel = 32;

    CMFormatDescriptionRef format = nullptr;
    if (CMAudioFormatDescriptionCreate(kCFAllocatorDefault,
                                       &description,
                                       0,
                                       nullptr,
                                       0,
                                       nullptr,
                                       nullptr,
                                       &format)
        != noErr)
        return nullptr;

    return format;
}

constexpr auto longestAudioWait = Time::MS {200};
constexpr auto writeRetryNanoseconds = 2 * NSEC_PER_MSEC;

CMTime videoTime(double seconds)
{
    return CMTimeMakeWithSeconds(seconds, 600);
}
} // namespace

bool canEncode(VideoCodec codec)
{
    if (codec == VideoCodec::H264)
        return true;

    static const auto hasAlphaEncoder =
        isInSystemEncoderList(kCMVideoCodecType_HEVCWithAlpha);
    return hasAlphaEncoder;
}

AppleMovie::AppleMovie(const WriterPatience& patienceToUse)
    : patience(patienceToUse)
    , writeQueue(dispatch_queue_create("eacp.video.write", DISPATCH_QUEUE_SERIAL))
{
}

AppleMovie::~AppleMovie()
{
    dispatch_release(writeQueue);
}

bool AppleMovie::begin(const FilePath& path, const EncoderSpec& spec)
{
    if (!canWriteTo(path, spec.video.codec))
        return false;

    width = spec.video.width;
    height = spec.video.height;
    keepsAlpha = spec.video.codec == VideoCodec::HevcWithAlpha;

    auto* url = [NSURL fileURLWithPath:Strings::toNSString(path.str())];
    [[NSFileManager defaultManager] removeItemAtURL:url error:nil];

    NSError* error = nil;
    auto* writerObject = [[AVAssetWriter alloc] initWithURL:url
                                                   fileType:fileTypeForPath(path)
                                                      error:&error];
    if (writerObject == nil)
        return false;

    auto* in = makeVideoInput(spec.video);

    NSDictionary* pixelAttributes = @{
        (id) kCVPixelBufferPixelFormatTypeKey : @(kCVPixelFormatType_32BGRA),
        (id) kCVPixelBufferWidthKey : @(width),
        (id) kCVPixelBufferHeightKey : @(height),
        (id) kCVPixelBufferMetalCompatibilityKey : @YES,
        (id) kCVPixelBufferIOSurfacePropertiesKey : @ {}
    };

    auto* ad = [[AVAssetWriterInputPixelBufferAdaptor alloc]
        initWithAssetWriterInput:in
        sourcePixelBufferAttributes:pixelAttributes];

    auto* audioIn = spec.audio ? makeAudioInput(*spec.audio) : nil;
    auto format = CFRef<CMFormatDescriptionRef> {
        spec.audio ? makeAudioFormat(*spec.audio) : nullptr};

    auto ok = [writerObject canAddInput:in];

    if (ok)
        [writerObject addInput:in];

    if (ok && audioIn != nil)
    {
        ok = format && [writerObject canAddInput:audioIn];

        if (ok)
            [writerObject addInput:audioIn];
    }

    if (ok)
        ok = [writerObject startWriting];

    if (!ok)
    {
        [writerObject release];
        [in release];
        [ad release];
        [audioIn release];
        return false;
    }

    writer = writerObject;
    input = in;
    adaptor = ad;
    pool.reset(CVPixelBufferPoolRetain(ad.pixelBufferPool));
    audioInput = audioIn;
    audioFormat = std::move(format);
    audioSpec = spec.audio.value_or(AudioSpec {});
    frameDuration = CMTimeMake(1, std::max(spec.video.fps, 1));

    return true;
}

void AppleMovie::startSessionIfNeeded(CMTime pts)
{
    auto lock = Threads::ScopedLock {sessionMutex};

    if (sessionStarted)
        return;

    [writer.get() startSessionAtSourceTime:pts];
    sessionStarted = true;
}

void AppleMovie::extendSessionEnd(CMTime end)
{
    auto lock = Threads::ScopedLock {sessionMutex};

    if (!CMTIME_IS_VALID(sessionEnd) || CMTimeCompare(end, sessionEnd) > 0)
        sessionEnd = end;
}

void AppleMovie::endSession()
{
    auto lock = Threads::ScopedLock {sessionMutex};

    if (sessionStarted && CMTIME_IS_VALID(sessionEnd))
        [writer.get() endSessionAtSourceTime:sessionEnd];
}

bool AppleMovie::isWriting() const
{
    return [writer.get() status] == AVAssetWriterStatusWriting;
}

bool AppleMovie::isReadyForVideo() const
{
    return patience.allowsVideo() && [input.get() isReadyForMoreMediaData];
}

void AppleMovie::waitForInput(AVAssetWriterInput* in, Time::MS timeout) const
{
    auto deadline = Time::Deadline {timeout};

    while (![in isReadyForMoreMediaData] && isWriting() && !deadline.expired())
        Time::sleepMS(1);
}

AppleMovie::WriteResult AppleMovie::write(CVPixelBufferRef buffer, CMTime pts)
{
    auto lock = Threads::ScopedLock {videoMutex};

    if (videoFinished || !isWriting())
        return WriteResult::Refused;

    startSessionIfNeeded(pts);

    if (!isReadyForVideo())
        return WriteResult::NotReady;

    if (keepsAlpha)
        tagAsPremultiplied(buffer);

    if (![adaptor.get() appendPixelBuffer:buffer withPresentationTime:pts])
        return WriteResult::Refused;

    extendSessionEnd(CMTimeAdd(pts, frameDuration));
    return WriteResult::Written;
}

void AppleMovie::append(CVPixelBufferRef buffer, CMTime pts)
{
    write(buffer, pts);
}

void AppleMovie::waitUntilReady(Time::MS timeout)
{
    auto deadline = Time::Deadline {timeout};

    while (!(isReadyForVideo() && hasRoomForCapture()) && isWriting()
           && !deadline.expired())
        Time::sleepMS(1);
}

void AppleMovie::appendImage(const Graphics::Image& image, double ptsSeconds)
{
    if (!pool)
        return;

    auto buffer = encoderBufferFromPool(pool);
    if (!buffer)
        return;

    {
        auto pixels = Apple::PixelBufferLock {buffer};
        auto* dst = static_cast<std::uint8_t*>(pixels.baseAddress());
        auto dstStride = (int) CVPixelBufferGetBytesPerRow(buffer);

        if (keepsAlpha)
            premultiplyToBGRA(image, dst, width, height, dstStride);
        else
            compositeOverBlackBGRA(image, dst, width, height, dstStride);
    }

    append(buffer, videoTime(ptsSeconds));
}

bool AppleMovie::acceptsAudio() const
{
    auto lock = Threads::ScopedLock {audioMutex};
    return !finishing && audioInput && audioFormat;
}

void AppleMovie::appendAudio(const AudioBuffer& buffer, double ptsSeconds)
{
    auto lock = Threads::ScopedLock {audioMutex};

    if (finishing || !audioInput || !audioFormat || !buffer.isValid())
        return;

    auto channels = audioSpec.numChannels;
    auto frames = buffer.numFrames;
    interleaved.resize(frames * channels);

    for (auto channel = 0; channel < channels; ++channel)
    {
        auto source = buffer.channel(std::min(channel, buffer.numChannels - 1));
        auto* destination = interleaved.data() + channel;

        for (auto frame = 0; frame < frames; ++frame)
            destination[frame * channels] = source[frame];
    }

    auto byteCount = (std::size_t) interleaved.size() * sizeof(float);

    CMBlockBufferRef rawBlock = nullptr;
    if (CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault,
                                           nullptr,
                                           byteCount,
                                           kCFAllocatorDefault,
                                           nullptr,
                                           0,
                                           byteCount,
                                           kCMBlockBufferAssureMemoryNowFlag,
                                           &rawBlock)
        != kCMBlockBufferNoErr)
        return;

    auto block = CFRef<CMBlockBufferRef> {rawBlock};

    if (CMBlockBufferReplaceDataBytes(interleaved.data(), block.get(), 0, byteCount)
        != kCMBlockBufferNoErr)
        return;

    auto pts = CMTimeMakeWithSeconds(ptsSeconds, audioSpec.sampleRate);

    CMSampleBufferRef rawSample = nullptr;
    if (CMAudioSampleBufferCreateReadyWithPacketDescriptions(kCFAllocatorDefault,
                                                             block.get(),
                                                             audioFormat.get(),
                                                             frames,
                                                             pts,
                                                             nullptr,
                                                             &rawSample)
        != noErr)
        return;

    auto sample = CFRef<CMSampleBufferRef> {rawSample};

    startSessionIfNeeded(pts);

    waitForInput(audioInput.get(), longestAudioWait);

    if (![audioInput.get() isReadyForMoreMediaData])
        return;

    if ([audioInput.get() appendSampleBuffer:sample.get()])
        extendSessionEnd(CMTimeAdd(pts, CMTimeMake(frames, audioSpec.sampleRate)));
}

bool AppleEncoder::canCaptureNativeContent(Graphics::View& view,
                                           float scale,
                                           int probeWidth,
                                           int probeHeight)
{
    auto probeBuffer = makeMetalPixelBuffer(probeWidth, probeHeight);
    return probeBuffer && view.renderNativeContentToTarget(probeBuffer.get(), scale);
}

AppleEncoder::~AppleEncoder()
{
    if (auto current = currentMovie())
        current->abandon();
}

std::shared_ptr<AppleMovie> AppleEncoder::currentMovie() const
{
    auto lock = Threads::ScopedLock {movieMutex};
    return movie;
}

bool AppleEncoder::begin(const FilePath& path, const EncoderSpec& spec)
{
    auto next = std::make_shared<AppleMovie>(patience);

    if (!next->begin(path, spec))
        return false;

    if (auto previous = currentMovie())
        previous->abandon();

    auto lock = Threads::ScopedLock {movieMutex};
    movie = std::move(next);
    return true;
}

void AppleEncoder::append(CVPixelBufferRef buffer, CMTime pts)
{
    if (auto current = currentMovie())
        current->append(buffer, pts);
}

void AppleEncoder::appendImage(const Graphics::Image& image, double ptsSeconds)
{
    if (auto current = currentMovie())
        current->appendImage(image, ptsSeconds);
}

void AppleEncoder::appendAudio(const AudioBuffer& buffer, double ptsSeconds)
{
    if (auto current = currentMovie())
        current->appendAudio(buffer, ptsSeconds);
}

bool AppleEncoder::acceptsAudio() const
{
    auto current = currentMovie();
    return current && current->acceptsAudio();
}

void AppleEncoder::waitUntilReady(Time::MS timeout)
{
    if (auto current = currentMovie())
        current->waitUntilReady(timeout);
}

CaptureResult AppleEncoder::captureNativeContent(Graphics::View& view,
                                                 float scale,
                                                 double pts)
{
    if (auto current = currentMovie())
        return current->captureNativeContent(view, scale, pts);

    return CaptureResult::Unavailable;
}

int AppleEncoder::lostFrames() const
{
    auto current = currentMovie();
    return current ? current->lostFrames() : 0;
}

Threads::Async<void> AppleEncoder::finish()
{
    if (auto current = currentMovie())
        return current->finish();

    auto promise = Threads::AsyncPromise<void> {};
    promise.resolve();
    return promise.get();
}

bool AppleMovie::hasRoomForCapture() const
{
    auto lock = Threads::ScopedLock {captureMutex};
    return (int) captures.size() < maximumCapturesInFlight;
}

AppleMovie::CapturePtr AppleMovie::startCapture(double ptsSeconds)
{
    if (!pool)
        return {};

    auto capture = std::make_shared<Capture>();
    capture->buffer = encoderBufferFromPool(pool);
    capture->pts = videoTime(ptsSeconds);

    if (!capture->buffer)
        return {};

    auto lock = Threads::ScopedLock {captureMutex};
    captures.push_back(capture);
    return capture;
}

void AppleMovie::removeCapture(const CapturePtr& capture)
{
    auto lock = Threads::ScopedLock {captureMutex};
    std::erase(captures, capture);
}

CaptureResult AppleMovie::captureNativeContent(Graphics::View& view,
                                               float scale,
                                               double ptsSeconds)
{
    if (finishing || !isWriting())
        return CaptureResult::Unavailable;

    if (!hasRoomForCapture())
        return CaptureResult::Busy;

    auto capture = startCapture(ptsSeconds);

    if (!capture)
        return CaptureResult::Unavailable;

    auto done = [movie = shared_from_this(), capture](bool succeeded)
    { movie->captureCompleted(capture, succeeded); };

    auto rendered =
        view.renderNativeContentToTargetAsync(capture->buffer.get(), scale, done);

    if (rendered == Graphics::NativeRenderResult::Submitted)
    {
        startSessionIfNeeded(capture->pts);
        return CaptureResult::Accepted;
    }

    removeCapture(capture);

    return rendered == Graphics::NativeRenderResult::Busy
               ? CaptureResult::Busy
               : CaptureResult::Unavailable;
}

void AppleMovie::captureCompleted(const CapturePtr& capture, bool succeeded)
{
    {
        auto lock = Threads::ScopedLock {captureMutex};
        capture->state = succeeded ? CaptureState::Drawn : CaptureState::Failed;
    }

    scheduleWrites();
}

void AppleMovie::scheduleWrites()
{
    auto movie = shared_from_this();

    dispatch_async(writeQueue, ^{
        @autoreleasepool
        {
            movie->writeCompletedCaptures();
        }
    });
}

void AppleMovie::retryWritesLater()
{
    if (retryIsPending)
        return;

    retryIsPending = true;
    auto movie = shared_from_this();

    dispatch_after(
        dispatch_time(DISPATCH_TIME_NOW, writeRetryNanoseconds), writeQueue, ^{
            @autoreleasepool
            {
                movie->retryIsPending = false;
                movie->writeCompletedCaptures();
            }
        });
}

AppleMovie::CapturePtr AppleMovie::firstCompletedCapture() const
{
    auto lock = Threads::ScopedLock {captureMutex};

    if (captures.empty() || captures.front()->state == CaptureState::Rendering)
        return {};

    return captures.front();
}

bool AppleMovie::isAbandoned() const
{
    auto lock = Threads::ScopedLock {captureMutex};
    return abandoned;
}

bool AppleMovie::hasGivenUpOnWriter()
{
    if (!finishing)
        return false;

    if (!givingUpOnWriter)
        givingUpOnWriter.emplace(patience.whenFinishing);

    return givingUpOnWriter->expired();
}

// Only for a completed capture, whose state no longer changes.
AppleMovie::WriteResult AppleMovie::writeCapture(const Capture& capture)
{
    if (capture.state == CaptureState::Failed || isAbandoned())
        return WriteResult::Refused;

    auto result = write(capture.buffer, capture.pts);

    if (result == WriteResult::NotReady && hasGivenUpOnWriter())
        return WriteResult::Refused;

    return result;
}

void AppleMovie::writeCompletedCaptures()
{
    while (auto capture = firstCompletedCapture())
    {
        auto result = writeCapture(*capture);

        if (result == WriteResult::NotReady)
        {
            // An input can stay busy until the other has data or is finished.
            if (finishing)
                finishAudio();

            retryWritesLater();
            return;
        }

        if (result == WriteResult::Written)
        {
            ++writtenFrames;
            givingUpOnWriter.reset();
        }
        else
        {
            ++lostFrameCount;
        }

        removeCapture(capture);
    }

    if (isReadyToClose())
        close();
}

bool AppleMovie::isReadyToClose() const
{
    auto lock = Threads::ScopedLock {captureMutex};
    return finishing && !closed && captures.empty();
}

void AppleMovie::abandon()
{
    auto lock = Threads::ScopedLock {captureMutex};
    abandoned = !finishing;
}

Threads::Async<void> AppleMovie::finish()
{
    finishing = true;
    scheduleWrites();
    return finished.get();
}

void AppleMovie::finishAudio()
{
    auto lock = Threads::ScopedLock {audioMutex};

    if (audioInput)
        [audioInput.get() markAsFinished];

    // The writer keeps its own retain on the input until it finishes.
    audioInput.release();
    audioFormat.release();
}

void AppleMovie::close()
{
    closed = true;

    {
        auto lock = Threads::ScopedLock {videoMutex};
        [input.get() markAsFinished];
        videoFinished = true;
    }

    finishAudio();
    endSession();

    auto movie = shared_from_this();

    [writer.get() finishWritingWithCompletionHandler:^{
        movie->countFramesOfFailedFile();
        Threads::callAsync([promise = movie->finished] { promise.resolve(); });
    }];
}

// After close(), when the write queue leaves writtenFrames alone.
void AppleMovie::countFramesOfFailedFile()
{
    if ([writer.get() status] != AVAssetWriterStatusCompleted)
        lostFrameCount += writtenFrames;
}

OwningPointer<Encoder> makeEncoder()
{
    return makeOwned<AppleEncoder>();
}

} // namespace eacp::Video
