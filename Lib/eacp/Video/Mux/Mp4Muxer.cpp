#include "Mp4Muxer.h"
#include "BoxWriter.h"
#include "../Demux/FourCC.h"

#include <eacp/Core/Utils/Strings.h>

#include <limits>

namespace eacp::Video
{
namespace
{
constexpr auto mediaDataHeaderSize = 16;

struct AacConfig
{
    std::uint32_t sampleRate = 0;
    int numChannels = 0;
};

std::optional<AacConfig> parseAacLcConfig(Span<const std::uint8_t> bytes)
{
    constexpr auto lowComplexity = 2;
    constexpr auto index48000 = 3;
    constexpr auto index44100 = 4;
    constexpr auto maxSize = 64;

    if (bytes.size() < 2 || bytes.size() > maxSize)
        return {};

    auto objectType = bytes[0] >> 3;
    auto rateIndex = (bytes[0] & 7) << 1 | bytes[1] >> 7;
    auto numChannels = bytes[1] >> 3 & 15;

    if (objectType != lowComplexity
        || (rateIndex != index48000 && rateIndex != index44100) || numChannels < 1
        || numChannels > 2)
        return {};

    return AacConfig {.sampleRate = rateIndex == index48000 ? 48000u : 44100u,
                      .numChannels = numChannels};
}

bool isValidVideoSpec(const Mp4VideoTrackSpec& spec)
{
    constexpr auto maxSize = int {std::numeric_limits<std::uint16_t>::max()};

    return spec.width > 0 && spec.width <= maxSize && spec.height > 0
           && spec.height <= maxSize && spec.timescale > 0;
}

Mp4::Mp4Brand brandForPath(const FilePath& path)
{
    return Strings::toLower(path.extension()) == ".mp4" ? Mp4::Mp4Brand::Mp4
                                                        : Mp4::Mp4Brand::QuickTime;
}

Vector<std::uint8_t> makeMediaDataHeader(std::uint64_t boxSize)
{
    auto header = Mp4::BoxWriter {};
    header.writeU32(1);
    header.writeU32(Mp4::fourcc("mdat"));
    header.writeU64(boxSize);
    return header.data();
}
} // namespace

bool Mp4Muxer::TrackWriter::accepts(const SampleTime& time) const
{
    if (tables.sampleSizes.empty())
        return time.start >= 0;

    return time.start > lastStart
           && time.start - lastStart <= std::numeric_limits<std::uint32_t>::max()
           && tables.sampleSizes.size() < std::numeric_limits<int>::max();
}

bool Mp4Muxer::TrackWriter::isChunkFull() const
{
    return lastStart - chunkStart >= std::int64_t {tables.timescale};
}

void Mp4Muxer::TrackWriter::add(const SampleTime& time,
                                std::uint32_t size,
                                std::uint64_t fileOffset,
                                bool startsChunk)
{
    if (tables.sampleSizes.empty())
        tables.startTime = static_cast<std::uint64_t>(time.start);
    else
        tables.sampleDurations.back() =
            static_cast<std::uint32_t>(time.start - lastStart);

    if (startsChunk)
    {
        tables.chunks.push_back({.fileOffset = fileOffset});
        chunkStart = time.start;
    }

    ++tables.chunks.back().sampleCount;
    tables.sampleSizes.push_back(size);
    tables.sampleDurations.push_back(time.duration);
    lastStart = time.start;
}

bool Mp4Muxer::open(const FilePath& path, const Mp4MuxerSpec& specToUse)
{
    file.reset();
    spec = specToUse;
    brand = brandForPath(path);
    parameterSets = {};
    video = {};
    audio = {};
    lastWritten = nullptr;
    filePosition = 0;
    writeFailed = false;

    if (!isValidVideoSpec(spec.video))
        return false;

    video.tables.timescale = spec.video.timescale;

    if (spec.audio)
    {
        auto config = parseAacLcConfig(spec.audio->audioSpecificConfig);

        if (!config)
            return false;

        audio.tables.timescale = config->sampleRate;
        audio.tables.skippedDuration = spec.audio->primingFrames;
    }

    file.emplace(path);

    auto fileType = Mp4::makeFileTypeBox(brand);
    auto mediaDataHeader = makeMediaDataHeader(mediaDataHeaderSize);
    mediaDataStart = fileType.size();

    auto wroteHeaders = write(fileType) && write(mediaDataHeader);

    if (!wroteHeaders)
        file.reset();

    return wroteHeaders;
}

bool Mp4Muxer::write(Span<const std::uint8_t> bytes)
{
    if (!file || writeFailed)
        return false;

    writeFailed = !file->write(bytes);
    filePosition += bytes.getSize();
    return !writeFailed;
}

bool Mp4Muxer::writeSample(TrackWriter& track,
                           Span<const std::uint8_t> bytes,
                           const SampleTime& time)
{
    auto fileOffset = filePosition;

    if (!write(bytes))
        return false;

    auto startsChunk = lastWritten != &track || track.isChunkFull();
    track.add(
        time, static_cast<std::uint32_t>(bytes.size()), fileOffset, startsChunk);
    lastWritten = &track;
    return true;
}

bool Mp4Muxer::appendVideo(Span<const std::uint8_t> accessUnit,
                           std::int64_t presentationTime,
                           std::uint32_t duration)
{
    using enum Mp4::AvcNalType;

    if (!file || writeFailed)
        return false;

    auto newSets = parameterSets;
    auto keyframe = false;
    auto sample = Mp4::BoxWriter {};
    auto foundNal = false;

    for (auto nal: Mp4::splitAnnexB(accessUnit))
    {
        foundNal = true;

        if (Mp4::isNalOfType(nal, SequenceParameterSet)
            || Mp4::isNalOfType(nal, PictureParameterSet))
        {
            if (!newSets.add(nal))
                return false;

            continue;
        }

        if (Mp4::isNalOfType(nal, AccessUnitDelimiter))
            continue;

        keyframe = keyframe || Mp4::isNalOfType(nal, IdrSlice);
        sample.writeU32(static_cast<std::uint32_t>(nal.size()));
        sample.writeBytes(nal);
    }

    if (sample.data().empty())
    {
        parameterSets = newSets;
        return foundNal;
    }

    auto time = SampleTime {.start = presentationTime, .duration = duration};
    auto isFirst = video.tables.sampleSizes.empty();

    if (!newSets.isComplete() || (isFirst && !keyframe) || !video.accepts(time)
        || !writeSample(video, sample.data(), time))
        return false;

    parameterSets = newSets;

    if (keyframe)
        video.tables.keyframes.push_back(
            static_cast<std::uint32_t>(video.tables.sampleSizes.size()));

    return true;
}

bool Mp4Muxer::appendAudio(Span<const std::uint8_t> frame,
                           std::int64_t presentationTime,
                           std::uint32_t duration)
{
    auto time = SampleTime {.start = presentationTime, .duration = duration};

    return spec.audio && !frame.empty() && audio.accepts(time)
           && writeSample(audio, frame, time);
}

bool Mp4Muxer::finish()
{
    auto finished = file && !video.tables.sampleSizes.empty() && writeMovie();
    file.reset();
    return finished;
}

bool Mp4Muxer::writeMovie()
{
    auto movie = Mp4::Movie {};
    movie.brand = brand;
    movie.video = {.tables = std::move(video.tables),
                   .width = spec.video.width,
                   .height = spec.video.height,
                   .config = parameterSets.makeAvcConfig()};

    if (!audio.tables.sampleSizes.empty())
    {
        auto& config = spec.audio->audioSpecificConfig;
        movie.audio = {.tables = std::move(audio.tables),
                       .numChannels = parseAacLcConfig(config)->numChannels,
                       .audioSpecificConfig = config};
    }

    auto mediaDataHeader = makeMediaDataHeader(filePosition - mediaDataStart);
    auto movieBox = Mp4::makeMovieBox(movie);

    return write(movieBox) && file->flush() && file->seek(mediaDataStart)
           && write(mediaDataHeader) && file->flush();
}
} // namespace eacp::Video
