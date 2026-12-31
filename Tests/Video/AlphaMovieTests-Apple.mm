#import <CoreVideo/CoreVideo.h>

#include "Common.h"

#include <eacp/Core/Apple/PixelBufferLock.h>
#include <eacp/Core/ObjC/CFRef.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/GPU/GPU.h>
#include <eacp/TestSupport/Gate.h>
#include <eacp/Video/Demux/Mp4Demuxer.h>
#include <eacp/Video/Encoder.h>

using namespace nano;
using namespace eacp;
using namespace VideoTests;

namespace AlphaMovieTests
{
namespace
{
constexpr auto barWidth = 64;
constexpr auto barCount = 3;
constexpr auto movieWidth = barWidth * barCount;
constexpr auto movieHeight = 96;
constexpr auto frameCount = 8;
constexpr auto frameRate = 30;
constexpr auto verticesPerBar = 6;

// Codecs smear edges, so only pixels this far inside a bar are compared.
constexpr auto edgeMargin = 12;

constexpr auto alphaTolerance = 3;
constexpr auto colorTolerance = 4;

struct Bar
{
    const char* name;
    int red;
    int green;
    int blue;
    int alpha;
};

// Straight colours; the clear bar has one that must not leak into the movie.
constexpr Bar bars[barCount] = {{"clear", 255, 255, 255, 0},
                                {"half-clear", 200, 100, 40, 128},
                                {"solid", 30, 160, 220, 255}};

int premultiplied(int channel, int alpha)
{
    return (channel * alpha + 127) / 255;
}

struct BarVertex
{
    float position[2];
    float color[4];
};

struct BarShader final : GPU::ShaderProgram
{
    BarShader() { compile(); }

    void define() override
    {
        setPosition(float4(vertexInput(&BarVertex::position), 0.f, 1.f));
        setFragment(varying(vertexInput(&BarVertex::color)));
    }

    EACP_SHADER()
};

struct BarView final : GPU::GPUView
{
    BarView()
    {
        setBounds({0.f, 0.f, (float) movieWidth, (float) movieHeight});
        setSampleCount(1);

        for (auto index = 0; index < barCount; ++index)
            addBar(index);

        shader.setVertices(vertices.data(), vertices.size());
        shader.prepare(1,
                       false,
                       GPU::PrimitiveTopology::Triangles,
                       GPU::BlendMode::None);
    }

    void addBar(int index)
    {
        const auto& bar = bars[index];
        auto left = -1.f + 2.f * (float) index / barCount;
        auto right = -1.f + 2.f * (float) (index + 1) / barCount;

        auto addVertex = [&](float x, float y)
        {
            auto channel = [&](int value)
            { return (float) premultiplied(value, bar.alpha) / 255.f; };

            vertices.push_back({{x, y},
                                {channel(bar.red),
                                 channel(bar.green),
                                 channel(bar.blue),
                                 (float) bar.alpha / 255.f}});
        };

        addVertex(left, -1.f);
        addVertex(right, -1.f);
        addVertex(left, 1.f);
        addVertex(right, -1.f);
        addVertex(right, 1.f);
        addVertex(left, 1.f);
    }

    void render(GPU::Frame& frame) override
    {
        auto pass = frame.beginPass({Graphics::Color {0.f, 0.f, 0.f, 0.f}});
        pass.draw(shader);
    }

    Vector<BarVertex> vertices;
    BarShader shader;
};

Graphics::Image makeBarImage()
{
    auto pixels = Graphics::ImageData(movieWidth * movieHeight * 4);
    auto* rgba = pixels.data();

    for (auto y = 0; y < movieHeight; ++y)
    {
        for (auto x = 0; x < movieWidth; ++x)
        {
            const auto& bar = bars[x / barWidth];
            *rgba++ = (std::uint8_t) bar.red;
            *rgba++ = (std::uint8_t) bar.green;
            *rgba++ = (std::uint8_t) bar.blue;
            *rgba++ = (std::uint8_t) bar.alpha;
        }
    }

    return {movieWidth, movieHeight, std::move(pixels)};
}

bool canWriteAlpha(const char* testName)
{
    if (Video::canEncode(Video::VideoCodec::HevcWithAlpha))
        return true;

    LOG(testName, ": skipped, this system cannot write HEVC with alpha");
    return false;
}

struct AlphaMovie
{
    explicit AlphaMovie(bool withAudio = false)
    {
        auto spec = Video::EncoderSpec {};
        spec.video.width = movieWidth;
        spec.video.height = movieHeight;
        spec.video.bitrate = movieWidth * movieHeight * frameRate;
        spec.video.fps = frameRate;
        spec.video.codec = Video::VideoCodec::HevcWithAlpha;

        if (withAudio)
            spec.audio = Video::AudioSpec {};

        check(encoder->begin(file.path(), spec));
    }

    void addImages()
    {
        auto image = makeBarImage();

        for (auto index = 0; index < frameCount; ++index)
        {
            encoder->waitUntilReady(threadTestBound);
            encoder->appendImage(image, (double) index / frameRate);
        }
    }

    void addCaptures()
    {
        auto view = BarView {};

        for (auto index = 0; index < frameCount; ++index)
            check(capture(view, (double) index / frameRate));
    }

    bool capture(Graphics::View& view, double seconds)
    {
        auto deadline = Time::Deadline {threadTestBound};
        auto result = encoder->captureNativeContent(view, 1.f, seconds);

        while (result == Video::CaptureResult::Busy && !deadline.expired())
        {
            encoder->waitUntilReady(Time::MS {10});
            result = encoder->captureNativeContent(view, 1.f, seconds);
        }

        return result == Video::CaptureResult::Accepted;
    }

    void addSilence()
    {
        constexpr auto blockFrames = 1600;
        static const float silence[blockFrames] {};
        const float* channels[] = {silence, silence};

        for (auto index = 0; index < frameCount; ++index)
            encoder->appendAudio({channels, 2, blockFrames},
                                 (double) index / frameRate);
    }

    void finish()
    {
        encoder->finish().waitFor(threadTestBound);
        check(encoder->lostFrames() == 0);
    }

    TemporaryFile file {".mov"};
    OwningPointer<Video::Encoder> encoder = Video::makeEncoder();
};

struct BarError
{
    int alpha = 0;
    int color = 0;
};

BarError largestError(CVPixelBufferRef buffer, int barIndex)
{
    const auto& bar = bars[barIndex];
    auto pixels = Apple::lockForReading(buffer);
    const auto* bytes = static_cast<const std::uint8_t*>(pixels.baseAddress());
    auto stride = (int) CVPixelBufferGetBytesPerRow(buffer);
    auto error = BarError {};

    auto distance = [&](int actual, int straight)
    { return std::abs(actual - premultiplied(straight, bar.alpha)); };

    for (auto y = edgeMargin; y < movieHeight - edgeMargin; ++y)
    {
        for (auto x = edgeMargin; x < barWidth - edgeMargin; ++x)
        {
            const auto* bgra = bytes + y * stride + (barIndex * barWidth + x) * 4;

            error.alpha = std::max(error.alpha, std::abs(bgra[3] - bar.alpha));
            error.color = std::max({error.color,
                                    distance(bgra[0], bar.blue),
                                    distance(bgra[1], bar.green),
                                    distance(bgra[2], bar.red)});
        }
    }

    return error;
}

API_AVAILABLE(macos(12.0), ios(15.0))
bool isTaggedPremultiplied(CVPixelBufferRef buffer)
{
    auto mode = CFRef<CFTypeRef> {CVBufferCopyAttachment(
        buffer, kCVImageBufferAlphaChannelModeKey, nullptr)};

    return mode
           && CFEqual(mode.get(), kCVImageBufferAlphaChannelMode_PremultipliedAlpha);
}

void checkBars(const FilePath& path, const char* route)
{
    auto decoder = Video::makeDecoder();
    check(decoder->open(path));

    auto frame = Video::VideoFrame {};
    auto decoded = 0;
    BarError worst[barCount];

    while (decoder->nextFrame(frame))
    {
        auto buffer = (CVPixelBufferRef) frame.nativeBuffer();

        if (@available(macOS 12.0, iOS 15.0, *))
            check(isTaggedPremultiplied(buffer));

        for (auto index = 0; index < barCount; ++index)
        {
            auto error = largestError(buffer, index);
            worst[index].alpha = std::max(worst[index].alpha, error.alpha);
            worst[index].color = std::max(worst[index].color, error.color);
        }

        ++decoded;
    }

    check(decoded == frameCount);

    for (auto index = 0; index < barCount; ++index)
    {
        auto summary = Strings::format("{}, {} bar: alpha off by {}, colour by {}",
                                       route,
                                       bars[index].name,
                                       worst[index].alpha,
                                       worst[index].color);
        LOG(summary);
        check(worst[index].alpha <= alphaTolerance, summary);
        check(worst[index].color <= colorTolerance, summary);
    }
}
} // namespace

auto tImagesKeepAlpha = test("AlphaMovie/appendedImagesKeepTheirAlpha") = []
{
    if (!canWriteAlpha("AlphaMovie/appendedImagesKeepTheirAlpha"))
        return;

    auto movie = AlphaMovie {};
    movie.addImages();
    movie.finish();
    checkBars(movie.file.path(), "images");
};

auto tCapturesKeepAlpha = test("AlphaMovie/capturedViewsKeepTheirAlpha") = []
{
    if (!canWriteAlpha("AlphaMovie/capturedViewsKeepTheirAlpha"))
        return;

    if (!GPU::Device::shared().isValid())
    {
        LOG("AlphaMovie/capturedViewsKeepTheirAlpha: skipped, no GPU");
        return;
    }

    auto movie = AlphaMovie {};
    movie.addCaptures();
    movie.finish();
    checkBars(movie.file.path(), "captures");
};

auto tDemuxesAlphaMovie = test("AlphaMovie/demuxerFindsEveryPacketAndTheSound") = []
{
    if (!canWriteAlpha("AlphaMovie/demuxerFindsEveryPacketAndTheSound"))
        return;

    auto movie = AlphaMovie {true};
    movie.addImages();
    movie.addSilence();
    movie.finish();

    auto demuxer = Video::Mp4Demuxer {};
    check(demuxer.open(movie.file.path()));
    check(demuxer.track().codec == Video::Mp4Codec::Hevc);
    check(demuxer.track().width == movieWidth);
    check(demuxer.track().height == movieHeight);
    check(demuxer.samples().size() == frameCount);
    check(demuxer.audioTrack().present);
};
} // namespace AlphaMovieTests
