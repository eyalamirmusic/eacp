#include "Decoder.h"
#include "FrameImage.h"
#include "PresentationQueue.h"

#include "../Demux/AvcStream.h"
#include "../Demux/Mp4Demuxer.h"
#include "../Encode/OpenH264-Linux.h"
#include "../Mux/AvcBitstream.h"

#include <eacp/Core/Utils/Logging.h>

#include <codec_api.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace eacp::Video
{
namespace
{
// The largest picture OpenH264 takes, 4096x2304.
constexpr auto maxMacroblocks = 36864;

// More than such a picture takes uncompressed.
constexpr auto maxAccessUnitSize = 32 * 1024 * 1024;

// H.264 lets no more pictures wait for their turn.
constexpr auto maxReorderedPictures = 16;

// OpenH264 up to 2.7 decodes them with wrong pixels and reports no error.
constexpr auto bFrameProblem =
    "it has B-frames, which OpenH264 does not decode correctly";

struct H264DecoderDestroyer
{
    void operator()(ISVCDecoder* decoder) const
    {
        decoder->Uninitialize();
        destroyDecoder(decoder);
    }

    void (*destroyDecoder)(ISVCDecoder* decoder) = nullptr;
};

using H264DecoderPointer = std::unique_ptr<ISVCDecoder, H264DecoderDestroyer>;

std::string findUnsupportedFormat(const Mp4::AvcPictureFormat& format)
{
    constexpr auto baselineProfile = 66;
    constexpr auto mainProfile = 77;
    constexpr auto highProfile = 100;

    if (format.interlaced)
        return "interlaced video";

    if (format.lumaBitDepth != 8 || format.chromaBitDepth != 8)
        return "more than 8 bits per sample";

    if (format.chromaFormat == 0)
        return "monochrome video";

    if (format.chromaFormat != 1)
        return "4:2:2 or 4:4:4 chroma";

    if (format.profile != baselineProfile && format.profile != mainProfile
        && format.profile != highProfile)
        return Strings::format("H.264 profile {}", format.profile);

    if (format.macroblocks > maxMacroblocks)
        return Strings::format("a picture of {}x{}", format.width, format.height);

    return {};
}

std::optional<YuvMatrix> toYuvMatrix(int matrixCoefficients)
{
    switch (matrixCoefficients)
    {
        case 0:
        case 2:
            return {};
        case 4:
        case 5:
        case 6:
            return YuvMatrix::BT601;
        default:
            return YuvMatrix::BT709;
    }
}

bool isPicture(Span<const std::uint8_t> nal)
{
    return Mp4::isNalOfType(nal, Mp4::AvcNalType::Slice)
           || Mp4::isNalOfType(nal, Mp4::AvcNalType::IdrSlice);
}

struct PlanarPicture
{
    const std::uint8_t* luma = nullptr;
    const std::uint8_t* cb = nullptr;
    const std::uint8_t* cr = nullptr;
    int lumaStride = 0;
    int chromaStride = 0;
    int width = 0;
    int height = 0;
};

void interleaveRow(const std::uint8_t* __restrict cb,
                   const std::uint8_t* __restrict cr,
                   std::uint8_t* __restrict out,
                   int pairs)
{
    for (auto x = 0; x < pairs; ++x)
    {
        out[x * 2] = cb[x];
        out[x * 2 + 1] = cr[x];
    }
}

void copyToNv12(const PlanarPicture& picture, Vector<std::uint8_t>& out)
{
    auto width = picture.width;
    auto height = picture.height;
    out.resize(framePixelBytes(FramePixelFormat::NV12, width, height));
    auto* row = out.data();

    for (auto y = 0; y < height; ++y, row += width)
        std::memcpy(row,
                    picture.luma + std::ptrdiff_t {y} * picture.lumaStride,
                    static_cast<std::size_t>(width));

    for (auto y = 0; y < height / 2; ++y, row += width)
    {
        auto offset = std::ptrdiff_t {y} * picture.chromaStride;
        interleaveRow(picture.cb + offset, picture.cr + offset, row, width / 2);
    }
}
} // namespace

struct LinuxDecoder final : Decoder
{
    bool open(const FilePath& path) override
    {
        close();
        auto problem = load(path);

        if (problem.empty() && restart(0))
            return true;

        if (!problem.empty())
            LOGF("Video: cannot decode {}: {}", path.str(), problem);

        close();
        return false;
    }

    VideoInfo info() const override { return videoInfo; }

    bool nextFrame(VideoFrame& out) override
    {
        while (decoder != nullptr)
        {
            auto frame = queue.takeNext();

            if (!frame && !decodeMore())
                stopDecoding();

            if (frame && frame->isValid())
            {
                out = std::move(*frame);
                return true;
            }
        }

        return false;
    }

    void seek(double seconds, SeekMode mode) override
    {
        if (!isOpen())
            return;

        auto time = std::min(std::max(0.0, seconds), videoInfo.duration);
        auto target = std::llround(time * demuxer.track().timescale);
        auto first = idrBefore(queue.sampleAt(target));

        discardBefore = mode == SeekMode::Accurate ? target : 0;
        restart(first);
    }

private:
    bool isOpen() const { return library.has_value(); }

    void close()
    {
        stopDecoding();
        library.reset();
        videoInfo = {};
        discardBefore = 0;
    }

    void stopDecoding() { decoder.reset(); }

    // Empty on success.
    std::string load(const FilePath& path)
    {
        if (!demuxer.open(path))
            return "it is not an MP4 with an H.264 track";

        auto& track = demuxer.track();

        if (track.codec != Mp4Codec::H264)
            return "HEVC is not supported on Linux";

        if (!track.unsupportedFeature.empty())
            return track.unsupportedFeature + " is not supported";

        auto parsedConfig = Mp4::parseAvcConfig(track.codecConfig);

        if (!parsedConfig)
            return "its avcC box is malformed";

        config = std::move(*parsedConfig);

        if (config.firstSps.empty())
            config.firstSps = findSpsInFirstSample();

        auto parsedFormat = Mp4::parseSps(config.firstSps);

        if (!parsedFormat)
            return "it has no readable sequence parameter set";

        auto unsupported = findUnsupportedFormat(*parsedFormat);

        if (!unsupported.empty())
            return unsupported + " is not supported on Linux";

        if (!isIdr(0))
            return "it does not start with an IDR picture";

        queue = PresentationQueue {demuxer.samples()};

        if (queue.reorders())
            return bFrameProblem;

        auto loaded = loadOpenH264();

        if (!loaded.library)
            return loaded.problem;

        library = std::move(loaded.library);
        readInfo(*parsedFormat);
        return {};
    }

    Vector<std::uint8_t> findSpsInFirstSample() const
    {
        auto sps = Vector<std::uint8_t> {};

        auto keepSps = [&](Span<const std::uint8_t> nal)
        {
            if (sps.empty()
                && Mp4::isNalOfType(nal, Mp4::AvcNalType::SequenceParameterSet))
                sps.assign(nal.begin(), nal.end());
        };

        Mp4::visitNals(demuxer.sampleBytes(0), config.lengthPrefixSize, keepSps);
        return sps;
    }

    void readInfo(const Mp4::AvcPictureFormat& format)
    {
        auto& track = demuxer.track();
        auto& samples = demuxer.samples();

        auto containerColour = track.colour.value_or(Mp4Colour {});
        auto containerMatrix = toYuvMatrix(containerColour.matrix)
                                   .value_or(yuvMatrixForHeight(format.height));
        yuvMatrix = toYuvMatrix(format.colourMatrix).value_or(containerMatrix);
        fullRangeYuv = format.fullRange.value_or(containerColour.fullRange);

        videoInfo.width = format.width;
        videoInfo.height = format.height;
        videoInfo.rotationDegrees = track.rotationDegrees;

        auto last = queue.sampleAt(std::numeric_limits<std::int64_t>::max());
        videoInfo.duration = std::max(0.0, demuxer.toSeconds(shownEndOf(last)));

        auto mediaDuration =
            samples.back().decodeTime + std::int64_t {samples.back().duration};

        if (mediaDuration > 0)
            videoInfo.frameRate = samples.size() / demuxer.toSeconds(mediaDuration);
    }

    bool restart(int sample)
    {
        firstSample = sample;
        nextSample = sample;
        isFlushed = false;
        hasFailed = false;
        queue.restart(sample);
        return createDecoder();
    }

    bool createDecoder()
    {
        stopDecoding();
        auto* created = static_cast<ISVCDecoder*>(nullptr);

        if (library->createDecoder(&created) != 0 || created == nullptr)
            return failToStart(
                "the OpenH264 found creates no decoder, as a stub build of it does");

        decoder = {created, H264DecoderDestroyer {library->destroyDecoder}};

        auto level = static_cast<int>(WELS_LOG_ERROR);
        auto callback = WelsTraceCallback {logOpenH264Message};
        decoder->SetOption(DECODER_OPTION_TRACE_LEVEL, &level);
        decoder->SetOption(DECODER_OPTION_TRACE_CALLBACK, &callback);

        auto parameters = SDecodingParam {};
        parameters.uiTargetDqLayer = std::numeric_limits<unsigned char>::max();
        parameters.eEcActiveIdc = ERROR_CON_DISABLE;
        parameters.sVideoProperty.size = sizeof(parameters.sVideoProperty);
        parameters.sVideoProperty.eVideoBsType = VIDEO_BITSTREAM_AVC;

        if (decoder->Initialize(&parameters) != cmResultSuccess)
            return failToStart("OpenH264 did not initialize");

        return true;
    }

    bool failToStart(const std::string& reason)
    {
        LOG("Video: no H.264 decoder: ", reason);
        stopDecoding();
        return false;
    }

    bool isIdr(int sample) const
    {
        auto found = false;
        auto checkNal = [&](Span<const std::uint8_t> nal)
        { found |= Mp4::isNalOfType(nal, Mp4::AvcNalType::IdrSlice); };

        Mp4::visitNals(
            demuxer.sampleBytes(sample), config.lengthPrefixSize, checkNal);
        return found;
    }

    int idrBefore(int sample) const
    {
        while (sample > 0 && !(demuxer.samples()[sample].keyframe && isIdr(sample)))
            --sample;

        return sample;
    }

    std::int64_t shownStartOf(int sample) const
    {
        return std::max(std::int64_t {0},
                        demuxer.samples()[sample].presentationTime);
    }

    std::int64_t shownEndOf(int sample) const
    {
        auto end =
            demuxer.samples()[sample].presentationTime + queue.durationOf(sample);
        return std::min(end, demuxer.track().presentationEnd.value_or(end));
    }

    bool isShown(int sample) const
    {
        auto end = shownEndOf(sample);
        return end > discardBefore && end > shownStartOf(sample);
    }

    // False once no more pictures can come.
    bool decodeMore()
    {
        if (isFlushed)
        {
            if (!hasFailed && !queue.hasTakenAll())
                LOG("Video: decoding stops: OpenH264 left out a picture");

            return false;
        }

        auto sample = nextSample;
        auto atEnd = sample == demuxer.samples().size();

        if (!atEnd)
            ++nextSample;

        auto problem = atEnd ? flush() : decodeSample(sample);

        if (!problem.empty())
            giveUpAt(sample, problem);

        return true;
    }

    // The pictures shown before the damaged one still come out.
    void giveUpAt(int sample, const std::string& problem)
    {
        LOGF("Video: decoding stops at sample {}: {}", sample, problem);
        hasFailed = true;
        nextSample = sample;
        flush();
    }

    // Empty on success, as for the functions below.
    std::string decodeSample(int sample)
    {
        auto bytes = demuxer.sampleBytes(sample);

        if (bytes.size() > maxAccessUnitSize)
            return "it is too large";

        accessUnit.clear();
        auto hasPicture = false;
        auto isBFrame = false;

        if (sample == firstSample)
            accessUnit.addFrom(config.parameterSets);

        auto addNal = [&](Span<const std::uint8_t> nal)
        {
            hasPicture |= isPicture(nal);
            isBFrame |= Mp4::isBSlice(nal);
            Mp4::appendAnnexB(nal, accessUnit);
        };

        if (!Mp4::visitNals(bytes, config.lengthPrefixSize, addNal))
            return "its NAL unit lengths are wrong";

        if (isBFrame)
            return bFrameProblem;

        if (!hasPicture && !queue.add(sample, {}))
            return "it is out of order";

        if (accessUnit.empty())
            return {};

        auto problem = submit(sample, accessUnit);

        if (problem.empty())
            problem = submit(sample, {});

        if (problem.empty() && queue.heldFrames() > maxReorderedPictures)
            return "a picture shown before it is missing";

        return problem;
    }

    // No bytes means that the access unit is complete.
    std::string submit(int sample, Span<const std::uint8_t> bytes)
    {
        std::uint8_t* planes[3] = {};
        auto output = SBufferInfo {};
        output.uiInBsTimeStamp = timestampOf(sample);

        auto* data = bytes.empty() ? nullptr : bytes.data();
        auto state = decoder->DecodeFrame2(data, bytes.size(), planes, &output);

        if (state != dsErrorFree)
            return Strings::format("OpenH264 reports error {:#x}",
                                   static_cast<int>(state));

        return collect(planes, output);
    }

    std::string flush()
    {
        isFlushed = true;

        auto endOfStream = 1;
        decoder->SetOption(DECODER_OPTION_END_OF_STREAM, &endOfStream);

        auto remaining = 0;
        decoder->GetOption(DECODER_OPTION_NUM_OF_FRAMES_REMAINING_IN_BUFFER,
                           &remaining);

        for (auto i = 0; i < remaining; ++i)
        {
            std::uint8_t* planes[3] = {};
            auto output = SBufferInfo {};

            if (decoder->FlushFrame(planes, &output) != dsErrorFree)
                return "OpenH264 did not hand over its last pictures";

            auto problem = collect(planes, output);

            if (!problem.empty())
                return problem;
        }

        return {};
    }

    // OpenH264 hands a picture's timestamp back with it, and 0 for none.
    static unsigned long long timestampOf(int sample)
    {
        return static_cast<unsigned long long>(sample) + 1;
    }

    static int sampleOf(unsigned long long timestamp)
    {
        return static_cast<int>(timestamp) - 1;
    }

    std::string collect(std::uint8_t* const* planes, const SBufferInfo& output)
    {
        if (output.iBufferStatus != 1)
            return {};

        auto sample = sampleOf(output.uiOutYuvTimeStamp);
        auto& buffer = output.UsrData.sSystemBuffer;
        auto picture = PlanarPicture {.luma = planes[0],
                                      .cb = planes[1],
                                      .cr = planes[2],
                                      .lumaStride = buffer.iStride[0],
                                      .chromaStride = buffer.iStride[1],
                                      .width = buffer.iWidth,
                                      .height = buffer.iHeight};

        if (sample < firstSample || sample >= nextSample || picture.width <= 0
            || picture.height <= 0 || picture.luma == nullptr
            || picture.cb == nullptr || picture.cr == nullptr)
            return "OpenH264 returned an unusable picture";

        auto frame = isShown(sample) ? makeFrame(sample, picture) : VideoFrame {};

        if (!queue.add(sample, std::move(frame)))
            return "OpenH264 returned a picture twice";

        return {};
    }

    VideoFrame makeFrame(int sample, const PlanarPicture& picture)
    {
        auto pixels = acquirePixelBuffer();
        copyToNv12(picture, *pixels);

        auto start = shownStartOf(sample);
        auto frameInfo = FrameInfo {};
        frameInfo.width = picture.width;
        frameInfo.height = picture.height;
        frameInfo.format = FramePixelFormat::NV12;
        frameInfo.bytesPerRow = picture.width;
        frameInfo.yuvMatrix = yuvMatrix;
        frameInfo.fullRangeYuv = fullRangeYuv;
        frameInfo.seconds = demuxer.toSeconds(start);
        frameInfo.duration = demuxer.toSeconds(shownEndOf(sample) - start);

        return VideoFrame::fromPixelBuffer(std::move(pixels), frameInfo);
    }

    std::shared_ptr<Vector<std::uint8_t>> acquirePixelBuffer()
    {
        for (auto& candidate: pixelBuffers)
            if (candidate.use_count() == 1)
                return candidate;

        auto fresh = std::make_shared<Vector<std::uint8_t>>();
        pixelBuffers.add(fresh);
        return fresh;
    }

    std::optional<OpenH264Library> library;
    H264DecoderPointer decoder;

    Mp4Demuxer demuxer;
    Mp4::AvcConfig config;
    PresentationQueue queue;

    VideoInfo videoInfo;
    YuvMatrix yuvMatrix = YuvMatrix::BT709;
    bool fullRangeYuv = false;

    int firstSample = 0;
    int nextSample = 0;
    bool isFlushed = false;
    bool hasFailed = false;

    // In the track's timescale.
    std::int64_t discardBefore = 0;

    Vector<std::uint8_t> accessUnit;
    Vector<std::shared_ptr<Vector<std::uint8_t>>> pixelBuffers;
};

OwningPointer<Decoder> makeDecoder()
{
    return makeOwned<LinuxDecoder>();
}

Graphics::Image nativeBufferToImage(void*)
{
    return {};
}
} // namespace eacp::Video
