#include "SyntheticClip.h"

#include "Encoder.h"

#include <eacp/Core/Utils/File.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/StdPath.h>
#include <eacp/Graphics/Image/Image.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <system_error>

namespace eacp::Video
{
namespace
{
constexpr Graphics::Color clipPalette[] = {{1.0f, 0.0f, 0.0f},
                                           {0.0f, 1.0f, 0.0f},
                                           {0.0f, 0.0f, 1.0f},
                                           {1.0f, 1.0f, 0.0f},
                                           {1.0f, 0.0f, 1.0f},
                                           {0.0f, 1.0f, 1.0f},
                                           {1.0f, 1.0f, 1.0f},
                                           {0.1f, 0.1f, 0.1f}};

constexpr auto paletteSize = (int) (sizeof(clipPalette) / sizeof(clipPalette[0]));

int toEven(int value)
{
    return std::max(2, value - (value % 2));
}

void drawSweep(Graphics::Image& image, int index, int frameCount)
{
    auto width = image.width();
    auto height = image.height();
    auto progress = frameCount > 1 ? (float) index / (float) (frameCount - 1) : 0.0f;

    auto barWidth = std::max(8, width / 12);
    auto barX = (int) (progress * (float) (width - barWidth));
    auto top = height / 3;
    auto bottom = height - height / 3;

    for (auto y = top; y < bottom; ++y)
        for (auto x = barX; x < barX + barWidth; ++x)
            image.set(x, y, Graphics::Color::gray(0.85f));
}
constexpr auto toneFrequency = 440.0;
constexpr auto toneAmplitude = 0.25f;
constexpr auto twoPi = 6.283185307179586;

class ToneBlock
{
public:
    ToneBlock(const AudioSpec& spec, int maxFrames)
        : channelCount(spec.numChannels)
        , sampleRate(spec.sampleRate)
        , capacity(maxFrames)
    {
        samples.resize(channelCount * capacity);
        channels.resize(channelCount);

        for (auto channel = 0; channel < channelCount; ++channel)
            channels[channel] = samples.data() + channel * capacity;
    }

    AudioBuffer fill(std::int64_t startFrame, int frames)
    {
        for (auto frame = 0; frame < frames; ++frame)
        {
            auto seconds = (double) (startFrame + frame) / sampleRate;
            auto value =
                toneAmplitude * (float) std::sin(twoPi * toneFrequency * seconds);

            for (auto channel = 0; channel < channelCount; ++channel)
                samples[channel * capacity + frame] = value;
        }

        return {channels.data(), channelCount, frames};
    }

private:
    Vector<float> samples;
    Vector<const float*> channels;
    int channelCount = 0;
    int sampleRate = 0;
    int capacity = 0;
};

std::string uniqueSuffix()
{
    auto device = std::random_device {};
    return std::to_string(device()) + "-" + std::to_string(device());
}
} // namespace

Graphics::Color syntheticFrameColor(int index)
{
    return clipPalette[((index % paletteSize) + paletteSize) % paletteSize];
}

int syntheticFrameCount(const SyntheticClipOptions& options)
{
    auto fps = std::max(1, options.fps);
    return std::max(1, (int) (options.duration * fps));
}

bool writeSyntheticClip(const FilePath& path, const SyntheticClipOptions& options)
{
    auto width = toEven(options.width);
    auto height = toEven(options.height);
    auto fps = std::max(1, options.fps);
    auto frameCount = syntheticFrameCount(options);

    constexpr auto pixelsPerBit = 10;
    auto defaultBitrate = width * height * fps / pixelsPerBit;
    auto bitrate = options.bitrate > 0 ? options.bitrate : defaultBitrate;

    auto spec = EncoderSpec {};
    spec.video.width = width;
    spec.video.height = height;
    spec.video.bitrate = bitrate;
    spec.video.fps = fps;
    spec.audio = options.audio;

    auto encoder = makeEncoder();

    if (!encoder->begin(path, spec))
        return false;

    auto image = Graphics::Image {width, height};

    auto audioFrameAt = [&](int frameIndex) -> std::int64_t
    {
        if (!options.audio)
            return 0;

        return (std::int64_t) frameIndex * options.audio->sampleRate / fps;
    };

    auto tone = std::optional<ToneBlock> {};

    if (options.audio)
        tone.emplace(*options.audio, (int) audioFrameAt(1) + 1);

    for (auto index = 0; index < frameCount; ++index)
    {
        auto color = syntheticFrameColor(index);

        for (auto y = 0; y < height; ++y)
            for (auto x = 0; x < width; ++x)
                image.set(x, y, color);

        drawSweep(image, index, frameCount);

        encoder->waitUntilReady(Time::MS {5000});
        encoder->appendImage(image, (double) index / fps);

        if (tone)
        {
            auto startFrame = audioFrameAt(index);
            auto frames = (int) (audioFrameAt(index + 1) - startFrame);

            encoder->appendAudio(tone->fill(startFrame, frames),
                                 (double) startFrame / options.audio->sampleRate);
        }
    }

    try
    {
        encoder->finish().waitFor(Time::MS {60'000});
    }
    catch (const Threads::AsyncError&)
    {
        return false;
    }

    return File {path}.exists();
}

FilePath cachedSyntheticClip(const SyntheticClipOptions& options)
{
    auto stem = "eacp-synthetic-" + std::to_string(toEven(options.width)) + "x"
                + std::to_string(toEven(options.height)) + "-"
                + std::to_string(std::max(1, options.fps)) + "fps-"
                + std::to_string(syntheticFrameCount(options))
                + (options.audio ? "-audio" : "");

    auto path = FilePath::cacheDirectory() / (stem + ".mp4");

    if (File {path}.exists())
        return path;

    auto temp =
        FilePath::cacheDirectory() / (stem + "." + uniqueSuffix() + ".partial.mp4");
    auto ec = std::error_code {};

    if (!writeSyntheticClip(temp, options))
    {
        std::filesystem::remove(toStdPath(temp), ec);
        return {};
    }

    std::filesystem::rename(toStdPath(temp), toStdPath(path), ec);

    if (ec)
    {
        std::filesystem::remove(toStdPath(temp), ec);
    }

    return File {path}.exists() ? path : FilePath {};
}
} // namespace eacp::Video
