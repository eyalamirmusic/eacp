#include "MovieBox.h"
#include "BoxWriter.h"
#include "../Demux/FourCC.h"

#include <algorithm>
#include <limits>

namespace eacp::Video::Mp4
{
namespace
{
constexpr auto videoTrackId = 1u;
constexpr auto audioTrackId = 2u;
constexpr auto fixedPointOne = 0x00010000u;
constexpr auto fullVolume = std::uint16_t {0x0100};
constexpr auto undeterminedLanguage = std::uint16_t {0x55C4};
constexpr auto selfContainedFlag = 1u;

bool needs64Bits(std::uint64_t value)
{
    // All ones in a 32-bit duration means "unknown".
    return value >= std::numeric_limits<std::uint32_t>::max();
}

std::uint64_t rescaleTime(std::uint64_t value, std::uint32_t from, std::uint32_t to)
{
    return value / from * to + (value % from * to + from / 2) / from;
}

class MovieBoxWriter
{
public:
    explicit MovieBoxWriter(const Movie& movieToWrite)
        : movie(movieToWrite)
        , movieTimescale(movieToWrite.video.tables.timescale)
    {
    }

    Vector<std::uint8_t> write()
    {
        out.writeBox(fourcc("moov"),
                     [&]
                     {
                         writeMovieHeader();
                         writeVideoTrack();

                         if (movie.audio)
                             writeAudioTrack(*movie.audio);
                     });

        return out.data();
    }

private:
    std::uint64_t toMovieTime(const TrackTables& tables, std::uint64_t time) const
    {
        return rescaleTime(time, tables.timescale, movieTimescale);
    }

    std::uint64_t trackEnd(const TrackTables& tables) const
    {
        return toMovieTime(tables, tables.startTime)
               + toMovieTime(tables, tables.playedDuration());
    }

    void writeMatrix()
    {
        constexpr auto one = 0x40000000u;

        writeRow(fixedPointOne, 0, 0);
        writeRow(0, fixedPointOne, 0);
        writeRow(0, 0, one);
    }

    void writeRow(std::uint32_t a, std::uint32_t b, std::uint32_t c)
    {
        out.writeU32(a);
        out.writeU32(b);
        out.writeU32(c);
    }

    void writeUnknownCreationTimes(bool is64Bit)
    {
        out.writeZeros(is64Bit ? 16 : 8);
    }

    void writeMovieHeader()
    {
        auto duration = trackEnd(movie.video.tables);

        if (movie.audio)
            duration = std::max(duration, trackEnd(movie.audio->tables));

        auto is64Bit = needs64Bits(duration);

        out.writeFullBox(fourcc("mvhd"),
                         is64Bit ? 1 : 0,
                         0,
                         [&]
                         {
                             writeUnknownCreationTimes(is64Bit);
                             out.writeU32(movieTimescale);
                             out.writeU32Or64(duration, is64Bit);
                             out.writeU32(fixedPointOne);
                             out.writeU16(fullVolume);
                             out.writeZeros(10);
                             writeMatrix();
                             out.writeZeros(24);
                             out.writeU32(movie.audio ? audioTrackId + 1
                                                      : videoTrackId + 1);
                         });
    }

    void writeVideoTrack()
    {
        auto& track = movie.video;

        out.writeBox(
            fourcc("trak"),
            [&]
            {
                writeTrackHeader(
                    track.tables, videoTrackId, 0, track.width, track.height);
                writeEditList(track.tables);
                writeMedia(
                    track.tables,
                    fourcc("vide"),
                    [&]
                    {
                        out.writeFullBox(
                            fourcc("vmhd"), 0, 1, [&] { out.writeZeros(8); });
                    },
                    [&] { writeAvcSampleEntry(track); });
            });
    }

    void writeAudioTrack(const AacTrack& track)
    {
        out.writeBox(
            fourcc("trak"),
            [&]
            {
                writeTrackHeader(track.tables, audioTrackId, fullVolume, 0, 0);
                writeEditList(track.tables);
                writeMedia(
                    track.tables,
                    fourcc("soun"),
                    [&]
                    {
                        out.writeFullBox(
                            fourcc("smhd"), 0, 0, [&] { out.writeZeros(4); });
                    },
                    [&] { writeAacSampleEntry(track); });
            });
    }

    void writeTrackHeader(const TrackTables& tables,
                          std::uint32_t trackId,
                          std::uint16_t volume,
                          int width,
                          int height)
    {
        constexpr auto enabledAndInMovie = 3u;

        auto duration = trackEnd(tables);
        auto is64Bit = needs64Bits(duration);

        out.writeFullBox(fourcc("tkhd"),
                         is64Bit ? 1 : 0,
                         enabledAndInMovie,
                         [&]
                         {
                             writeUnknownCreationTimes(is64Bit);
                             out.writeU32(trackId);
                             out.writeZeros(4);
                             out.writeU32Or64(duration, is64Bit);
                             out.writeZeros(12);
                             out.writeU16(volume);
                             out.writeZeros(2);
                             writeMatrix();
                             out.writeU32(static_cast<std::uint32_t>(width) << 16);
                             out.writeU32(static_cast<std::uint32_t>(height) << 16);
                         });
    }

    void writeEditList(const TrackTables& tables)
    {
        auto startsLate = tables.startTime > 0;

        if (!startsLate && tables.skippedDuration == 0)
            return;

        auto delay = toMovieTime(tables, tables.startTime);
        auto duration = toMovieTime(tables, tables.playedDuration());
        auto is64Bit =
            needs64Bits(std::max({delay, duration, tables.skippedDuration}));

        auto writeEntry = [&](std::uint64_t entryDuration, std::uint64_t mediaTime)
        {
            out.writeU32Or64(entryDuration, is64Bit);
            out.writeU32Or64(mediaTime, is64Bit);
            out.writeU32(fixedPointOne);
        };

        out.writeBox(fourcc("edts"),
                     [&]
                     {
                         out.writeFullBox(
                             fourcc("elst"),
                             is64Bit ? 1 : 0,
                             0,
                             [&]
                             {
                                 constexpr auto emptyEdit = ~std::uint64_t {0};

                                 out.writeU32(startsLate ? 2 : 1);

                                 if (startsLate)
                                     writeEntry(delay, emptyEdit);

                                 writeEntry(duration, tables.skippedDuration);
                             });
                     });
    }

    template <typename WriteMediaHeader, typename WriteSampleEntry>
    void writeMedia(const TrackTables& tables,
                    std::uint32_t handler,
                    WriteMediaHeader&& writeMediaHeader,
                    WriteSampleEntry&& writeSampleEntry)
    {
        out.writeBox(fourcc("mdia"),
                     [&]
                     {
                         writeMediaTimes(tables);
                         writeHandler(handler);
                         out.writeBox(fourcc("minf"),
                                      [&]
                                      {
                                          writeMediaHeader();
                                          writeDataReference();
                                          writeSampleTable(tables, writeSampleEntry);
                                      });
                     });
    }

    void writeMediaTimes(const TrackTables& tables)
    {
        auto duration = tables.mediaDuration();
        auto is64Bit = needs64Bits(duration);

        out.writeFullBox(fourcc("mdhd"),
                         is64Bit ? 1 : 0,
                         0,
                         [&]
                         {
                             writeUnknownCreationTimes(is64Bit);
                             out.writeU32(tables.timescale);
                             out.writeU32Or64(duration, is64Bit);
                             out.writeU16(undeterminedLanguage);
                             out.writeZeros(2);
                         });
    }

    void writeHandler(std::uint32_t handler)
    {
        constexpr auto emptyNameSize = 1;

        out.writeFullBox(fourcc("hdlr"),
                         0,
                         0,
                         [&]
                         {
                             out.writeU32(movie.brand == Mp4Brand::QuickTime
                                              ? fourcc("mhlr")
                                              : 0u);
                             out.writeU32(handler);
                             out.writeZeros(12 + emptyNameSize);
                         });
    }

    void writeDataReference()
    {
        out.writeBox(fourcc("dinf"),
                     [&]
                     {
                         out.writeFullBox(fourcc("dref"),
                                          0,
                                          0,
                                          [&]
                                          {
                                              out.writeU32(1);
                                              out.writeFullBox(fourcc("url "),
                                                               0,
                                                               selfContainedFlag,
                                                               [] {});
                                          });
                     });
    }

    template <typename WriteSampleEntry>
    void writeSampleTable(const TrackTables& tables,
                          WriteSampleEntry&& writeSampleEntry)
    {
        out.writeBox(fourcc("stbl"),
                     [&]
                     {
                         out.writeFullBox(fourcc("stsd"),
                                          0,
                                          0,
                                          [&]
                                          {
                                              out.writeU32(1);
                                              writeSampleEntry();
                                          });
                         writeDurations(tables);
                         writeKeyframes(tables);
                         writeSamplesPerChunk(tables);
                         writeSampleSizes(tables);
                         writeChunkOffsets(tables);
                     });
    }

    void writeSampleEntryHeader()
    {
        out.writeZeros(6);
        out.writeU16(1);
    }

    void writeAvcSampleEntry(const AvcTrack& track)
    {
        constexpr auto resolution72Dpi = 0x00480000u;
        constexpr auto depth24 = std::uint16_t {24};
        constexpr auto noColourTable = std::uint16_t {0xFFFF};

        out.writeBox(fourcc("avc1"),
                     [&]
                     {
                         writeSampleEntryHeader();
                         out.writeZeros(16);
                         out.writeU16(static_cast<std::uint16_t>(track.width));
                         out.writeU16(static_cast<std::uint16_t>(track.height));
                         out.writeU32(resolution72Dpi);
                         out.writeU32(resolution72Dpi);
                         out.writeZeros(4);
                         out.writeU16(1);
                         out.writeZeros(32);
                         out.writeU16(depth24);
                         out.writeU16(noColourTable);
                         out.writeBox(fourcc("avcC"),
                                      [&] { out.writeBytes(track.config); });
                     });
    }

    void writeAacSampleEntry(const AacTrack& track)
    {
        constexpr auto bitsPerSample = std::uint16_t {16};

        out.writeBox(fourcc("mp4a"),
                     [&]
                     {
                         writeSampleEntryHeader();
                         out.writeZeros(8);
                         out.writeU16(static_cast<std::uint16_t>(track.numChannels));
                         out.writeU16(bitsPerSample);
                         out.writeZeros(4);
                         out.writeU32(track.tables.timescale << 16);
                         writeElementaryStreamDescriptor(track);
                     });
    }

    void writeElementaryStreamDescriptor(const AacTrack& track)
    {
        constexpr auto descriptorHeaderSize = 2;
        constexpr auto esTag = std::uint8_t {3};
        constexpr auto decoderConfigTag = std::uint8_t {4};
        constexpr auto decoderSpecificTag = std::uint8_t {5};
        constexpr auto syncLayerTag = std::uint8_t {6};
        constexpr auto mpeg4Audio = std::uint8_t {0x40};
        constexpr auto audioStream = std::uint8_t {0x15};
        constexpr auto predefinedForMp4 = std::uint8_t {2};

        auto writeHeader = [&](std::uint8_t tag, int size)
        {
            out.writeU8(tag);
            out.writeU8(static_cast<std::uint8_t>(size));
        };

        auto configSize = track.audioSpecificConfig.size();
        auto decoderConfigSize = 13 + descriptorHeaderSize + configSize;
        auto syncLayerSize = 1;
        auto esSize = 3 + descriptorHeaderSize + decoderConfigSize
                      + descriptorHeaderSize + syncLayerSize;

        auto& sizes = track.tables.sampleSizes;
        auto totalBytes = std::uint64_t {0};

        for (auto size: sizes)
            totalBytes += size;

        auto duration = std::max(track.tables.mediaDuration(), std::uint64_t {1});
        auto averageBitrate = static_cast<std::uint32_t>(
            static_cast<double>(totalBytes) * 8.0 * track.tables.timescale
            / static_cast<double>(duration));

        out.writeFullBox(fourcc("esds"),
                         0,
                         0,
                         [&]
                         {
                             writeHeader(esTag, esSize);
                             out.writeZeros(3);
                             writeHeader(decoderConfigTag, decoderConfigSize);
                             out.writeU8(mpeg4Audio);
                             out.writeU8(audioStream);
                             out.writeU24(*std::ranges::max_element(sizes));
                             out.writeU32(averageBitrate);
                             out.writeU32(averageBitrate);
                             writeHeader(decoderSpecificTag, configSize);
                             out.writeBytes(track.audioSpecificConfig);
                             writeHeader(syncLayerTag, syncLayerSize);
                             out.writeU8(predefinedForMp4);
                         });
    }

    void writeTable(std::uint32_t type,
                    const Vector<std::uint32_t>& values,
                    int columns)
    {
        out.writeFullBox(
            type,
            0,
            0,
            [&]
            {
                out.writeU32(static_cast<std::uint32_t>(values.size() / columns));

                for (auto value: values)
                    out.writeU32(value);
            });
    }

    void writeDurations(const TrackTables& tables)
    {
        auto countsAndDurations = Vector<std::uint32_t> {};
        auto runCount = 0u;
        auto runDuration = 0u;

        auto endRun = [&]
        {
            if (runCount > 0)
                countsAndDurations.add({runCount, runDuration});
        };

        for (auto duration: tables.sampleDurations)
        {
            if (duration != runDuration)
            {
                endRun();
                runCount = 0;
                runDuration = duration;
            }

            ++runCount;
        }

        endRun();
        writeTable(fourcc("stts"), countsAndDurations, 2);
    }

    void writeKeyframes(const TrackTables& tables)
    {
        auto allAreKeyframes =
            tables.keyframes.empty()
            || tables.keyframes.size() == tables.sampleSizes.size();

        if (!allAreKeyframes)
            writeTable(fourcc("stss"), tables.keyframes, 1);
    }

    void writeSamplesPerChunk(const TrackTables& tables)
    {
        constexpr auto sampleDescriptionIndex = 1u;

        auto entries = Vector<std::uint32_t> {};
        auto previousCount = 0u;

        for (auto i = 0; i < tables.chunks.size(); ++i)
        {
            auto sampleCount = tables.chunks[i].sampleCount;

            if (sampleCount != previousCount)
                entries.add({static_cast<std::uint32_t>(i + 1),
                             sampleCount,
                             sampleDescriptionIndex});

            previousCount = sampleCount;
        }

        writeTable(fourcc("stsc"), entries, 3);
    }

    void writeSampleSizes(const TrackTables& tables)
    {
        out.writeFullBox(
            fourcc("stsz"),
            0,
            0,
            [&]
            {
                out.writeU32(0);
                out.writeU32(static_cast<std::uint32_t>(tables.sampleSizes.size()));

                for (auto size: tables.sampleSizes)
                    out.writeU32(size);
            });
    }

    void writeChunkOffsets(const TrackTables& tables)
    {
        auto lastOffset = tables.chunks.empty() ? std::uint64_t {0}
                                                : tables.chunks.back().fileOffset;
        auto is64Bit = lastOffset > std::numeric_limits<std::uint32_t>::max();

        out.writeFullBox(is64Bit ? fourcc("co64") : fourcc("stco"),
                         0,
                         0,
                         [&]
                         {
                             out.writeU32(
                                 static_cast<std::uint32_t>(tables.chunks.size()));

                             for (auto& chunk: tables.chunks)
                                 out.writeU32Or64(chunk.fileOffset, is64Bit);
                         });
    }

    const Movie& movie;
    std::uint32_t movieTimescale = 0;
    BoxWriter out;
};
} // namespace

std::uint64_t TrackTables::mediaDuration() const
{
    auto total = std::uint64_t {0};

    for (auto duration: sampleDurations)
        total += duration;

    return total;
}

std::uint64_t TrackTables::playedDuration() const
{
    auto total = mediaDuration();
    return total - std::min(total, skippedDuration);
}

Vector<std::uint8_t> makeFileTypeBox(Mp4Brand brand)
{
    auto out = BoxWriter {};

    out.writeBox(fourcc("ftyp"),
                 [&]
                 {
                     if (brand == Mp4Brand::QuickTime)
                     {
                         out.writeU32(fourcc("qt  "));
                         out.writeU32(0);
                         out.writeU32(fourcc("qt  "));
                         return;
                     }

                     out.writeU32(fourcc("mp42"));
                     out.writeU32(1);
                     out.writeU32(fourcc("isom"));
                     out.writeU32(fourcc("mp41"));
                     out.writeU32(fourcc("mp42"));
                 });

    return out.data();
}

Vector<std::uint8_t> makeMovieBox(const Movie& movie)
{
    return MovieBoxWriter {movie}.write();
}
} // namespace eacp::Video::Mp4
