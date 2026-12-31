#include "Mp4Demuxer.h"
#include "FourCC.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace eacp::Video::Mp4
{
namespace
{
// Big-endian. A read past the end returns zero or an empty span and latches
// !ok().
class BoxReader
{
public:
    explicit BoxReader(Span<const std::uint8_t> bytesToRead)
        : bytes(bytesToRead)
    {
    }

    bool ok() const { return !failed; }
    std::size_t position() const { return offset; }
    std::size_t remaining() const { return bytes.getSize() - offset; }

    Span<const std::uint8_t> readBytes(std::size_t count)
    {
        if (count > remaining())
        {
            failed = true;
            return {};
        }

        auto result = bytes.subspan(offset, count);
        offset += count;
        return result;
    }

    bool skip(std::size_t count)
    {
        if (count > remaining())
        {
            failed = true;
            return false;
        }

        offset += count;
        return true;
    }

    std::uint8_t readU8() { return static_cast<std::uint8_t>(readBigEndian(1)); }
    std::uint16_t readU16() { return static_cast<std::uint16_t>(readBigEndian(2)); }
    std::uint32_t readU32() { return static_cast<std::uint32_t>(readBigEndian(4)); }
    std::uint64_t readU64() { return readBigEndian(8); }
    std::int32_t readS32() { return static_cast<std::int32_t>(readU32()); }
    std::int64_t readS64() { return static_cast<std::int64_t>(readU64()); }

private:
    std::uint64_t readBigEndian(int count)
    {
        auto data = readBytes(count);
        auto value = std::uint64_t {0};

        for (auto byte: data)
            value = value << 8 | byte;

        return value;
    }

    Span<const std::uint8_t> bytes;
    std::size_t offset = 0;
    bool failed = false;
};

struct Box
{
    std::uint32_t type = 0;
    Span<const std::uint8_t> payload;
};

// False at the end of the span or on malformed input.
bool nextBox(BoxReader& reader, Box& out)
{
    if (reader.remaining() == 0)
        return false;

    auto size = std::uint64_t {reader.readU32()};
    auto type = reader.readU32();
    auto headerSize = std::uint64_t {8};

    if (size == 1)
    {
        size = reader.readU64();
        headerSize = 16;
    }
    else if (size == 0)
    {
        size = headerSize + reader.remaining();
    }

    if (!reader.ok() || size < headerSize)
        return false;

    auto payloadSize = size - headerSize;

    if (payloadSize > reader.remaining())
        return false;

    out.type = type;
    out.payload = reader.readBytes(static_cast<std::size_t>(payloadSize));
    return reader.ok();
}

bool findChild(Span<const std::uint8_t> parent, std::uint32_t type, Box& out)
{
    auto reader = BoxReader {parent};
    auto box = Box {};

    while (nextBox(reader, box))
    {
        if (box.type == type)
        {
            out = box;
            return true;
        }
    }

    return false;
}
} // namespace
} // namespace eacp::Video::Mp4

namespace eacp::Video
{
namespace
{
using namespace Mp4;

constexpr auto boxFtyp = fourcc("ftyp");
constexpr auto boxMoov = fourcc("moov");
constexpr auto boxTrak = fourcc("trak");
constexpr auto boxMdia = fourcc("mdia");
constexpr auto boxMdhd = fourcc("mdhd");
constexpr auto boxHdlr = fourcc("hdlr");
constexpr auto boxMinf = fourcc("minf");
constexpr auto boxStbl = fourcc("stbl");
constexpr auto boxStsd = fourcc("stsd");
constexpr auto boxStts = fourcc("stts");
constexpr auto boxCtts = fourcc("ctts");
constexpr auto boxStsc = fourcc("stsc");
constexpr auto boxStco = fourcc("stco");
constexpr auto boxCo64 = fourcc("co64");
constexpr auto boxStsz = fourcc("stsz");
constexpr auto boxStss = fourcc("stss");
constexpr auto boxMvhd = fourcc("mvhd");
constexpr auto boxTkhd = fourcc("tkhd");
constexpr auto boxEdts = fourcc("edts");
constexpr auto boxElst = fourcc("elst");
constexpr auto boxColr = fourcc("colr");

constexpr auto visualSampleEntrySize = 78;

constexpr auto maxTableEntries = std::uint64_t {1} << 30;

struct Mp4SttsEntry
{
    std::uint32_t count = 0;
    std::uint32_t delta = 0;
};

struct Mp4CttsEntry
{
    std::uint32_t count = 0;
    std::int64_t offset = 0;
};

struct Mp4StscEntry
{
    std::uint32_t firstChunk = 0;
    std::uint32_t samplesPerChunk = 0;
};

// Which part of the media the movie shows, and when.
struct Mp4Edit
{
    // Before the media starts, and of the media shown, in the movie's timescale. A
    // shown duration of 0 means all of it.
    std::uint64_t delay = 0;
    std::uint64_t shownDuration = 0;

    // Where in the media the movie starts, in the track's timescale.
    std::int64_t mediaStart = 0;
};

struct Mp4TrackTables
{
    Vector<Mp4SttsEntry> stts;
    Vector<Mp4CttsEntry> ctts;
    Vector<Mp4StscEntry> stsc;
    Vector<std::uint64_t> chunkOffsets;
    Vector<std::uint32_t> sampleSizes;
    Vector<std::uint32_t> syncSamples;
    std::uint32_t constantSampleSize = 0;
    std::uint32_t sampleCount = 0;
    bool hasCtts = false;
    bool hasStss = false;
};

bool tableFits(const BoxReader& reader,
               std::uint64_t entryCount,
               std::uint64_t entrySize)
{
    return entryCount <= maxTableEntries
           && entryCount * entrySize <= reader.remaining();
}

struct Mp4TrackParser
{
    bool parseFile(Span<const std::uint8_t> fileBytes)
    {
        auto reader = BoxReader {fileBytes};
        auto box = Box {};

        if (!nextBox(reader, box) || box.type != boxFtyp)
            return false;

        while (nextBox(reader, box))
            if (box.type == boxMoov)
                return parseMoov(box.payload);

        return false;
    }

    bool parseMoov(Span<const std::uint8_t> payload)
    {
        auto reader = BoxReader {payload};
        auto box = Box {};
        auto videoParsed = false;
        auto mvhd = Box {};
        auto movieDuration = std::uint64_t {0};

        if (findChild(payload, boxMvhd, mvhd)
            && !parseMdhd(mvhd.payload, movieTimescale, movieDuration))
            movieTimescale = 0;

        while (nextBox(reader, box))
        {
            if (box.type != boxTrak)
                continue;

            auto handler = trakHandler(box.payload);

            if (handler == fourcc("vide") && !videoParsed)
                videoParsed = parseTrak(box.payload);
            else if (handler == fourcc("soun") && !audio.present)
                parseAudioTrak(box.payload);
        }

        return videoParsed;
    }

    std::uint32_t trakHandler(Span<const std::uint8_t> trak) const
    {
        auto mdia = Box {};
        auto hdlr = Box {};

        if (!findChild(trak, boxMdia, mdia)
            || !findChild(mdia.payload, boxHdlr, hdlr))
            return 0;

        auto reader = BoxReader {hdlr.payload};
        reader.skip(8);

        auto handler = reader.readU32();
        return reader.ok() ? handler : 0;
    }

    void parseAudioTrak(Span<const std::uint8_t> trak)
    {
        auto mdia = Box {};
        auto mdhd = Box {};
        auto minf = Box {};
        auto stbl = Box {};
        auto stsd = Box {};

        if (!findChild(trak, boxMdia, mdia)
            || !findChild(mdia.payload, boxMdhd, mdhd)
            || !parseMdhd(mdhd.payload, audio.timescale, audio.duration))
            return;

        audio.present = true;

        if (findChild(mdia.payload, boxMinf, minf)
            && findChild(minf.payload, boxStbl, stbl)
            && findChild(stbl.payload, boxStsd, stsd))
            parseAudioSampleEntry(stsd.payload);
    }

    void parseAudioSampleEntry(Span<const std::uint8_t> stsd)
    {
        auto reader = BoxReader {stsd};
        reader.skip(4);
        auto entryCount = reader.readU32();

        auto entry = Box {};

        if (!reader.ok() || entryCount == 0 || !nextBox(reader, entry))
            return;

        auto entryReader = BoxReader {entry.payload};
        entryReader.skip(16);

        auto channels = entryReader.readU16();
        entryReader.skip(6);
        auto sampleRate = entryReader.readU32() >> 16;

        if (!entryReader.ok())
            return;

        audio.numChannels = static_cast<int>(channels);
        audio.sampleRate = static_cast<int>(sampleRate);
    }

    bool parseTrak(Span<const std::uint8_t> trak)
    {
        auto mdia = Box {};
        auto mdhd = Box {};
        auto minf = Box {};
        auto stbl = Box {};

        return findChild(trak, boxMdia, mdia)
               && findChild(mdia.payload, boxMdhd, mdhd) && parseMdhd(mdhd.payload)
               && findChild(mdia.payload, boxMinf, minf)
               && findChild(minf.payload, boxStbl, stbl) && parseStbl(stbl.payload)
               && parseEdits(trak) && parseTrackRotation(trak);
    }

    bool parseTrackRotation(Span<const std::uint8_t> trak)
    {
        auto tkhd = Box {};

        if (!findChild(trak, boxTkhd, tkhd))
            return true;

        auto reader = BoxReader {tkhd.payload};
        auto is64Bit = reader.readU8() == 1;
        reader.skip(3);
        reader.skip(is64Bit ? 32 : 20);
        reader.skip(16);

        auto cosine = reader.readS32();
        auto sine = reader.readS32();

        if (!reader.ok())
            return false;

        if (cosine == 0 && sine != 0)
            info.rotationDegrees = sine > 0 ? 90 : 270;
        else if (sine == 0 && cosine < 0)
            info.rotationDegrees = 180;

        return true;
    }

    bool parseEdits(Span<const std::uint8_t> trak)
    {
        constexpr auto normalRate = std::uint32_t {1} << 16;
        constexpr auto noMedia = std::int64_t {-1};

        auto edts = Box {};
        auto elst = Box {};

        if (!findChild(trak, boxEdts, edts)
            || !findChild(edts.payload, boxElst, elst))
            return true;

        auto reader = BoxReader {elst.payload};
        auto is64Bit = reader.readU8() == 1;
        reader.skip(3);
        auto entryCount = reader.readU32();

        if (!reader.ok() || !tableFits(reader, entryCount, is64Bit ? 20 : 12))
            return false;

        auto foundMedia = false;

        for (auto i = std::uint32_t {0}; i < entryCount; ++i)
        {
            auto duration =
                is64Bit ? reader.readU64() : std::uint64_t {reader.readU32()};
            auto mediaStart =
                is64Bit ? reader.readS64() : std::int64_t {reader.readS32()};
            auto rate = reader.readU32();

            if (foundMedia || (mediaStart != noMedia && rate != normalRate))
            {
                info.unsupportedFeature = "an edit list that cuts or retimes it";
                return true;
            }

            if (mediaStart == noMedia)
            {
                edit.delay += duration;
                continue;
            }

            foundMedia = true;
            edit.mediaStart = mediaStart;
            edit.shownDuration = duration;
        }

        return reader.ok();
    }

    bool parseMdhd(Span<const std::uint8_t> payload)
    {
        return parseMdhd(payload, info.timescale, info.duration);
    }

    static bool parseMdhd(Span<const std::uint8_t> payload,
                          std::uint32_t& timescaleOut,
                          std::uint64_t& durationOut)
    {
        auto reader = BoxReader {payload};
        auto is64Bit = reader.readU8() == 1;
        reader.skip(3);
        reader.skip(is64Bit ? 16 : 8);

        timescaleOut = reader.readU32();
        auto duration =
            is64Bit ? reader.readU64() : std::uint64_t {reader.readU32()};

        if (!reader.ok() || timescaleOut == 0)
            return false;

        auto allOnesMeansUnknown =
            is64Bit ? ~std::uint64_t {0} : std::uint64_t {~std::uint32_t {0}};
        durationOut = duration == allOnesMeansUnknown ? 0 : duration;
        return true;
    }

    bool parseStbl(Span<const std::uint8_t> stbl)
    {
        auto reader = BoxReader {stbl};
        auto box = Box {};

        while (nextBox(reader, box))
        {
            auto parsed = true;

            switch (box.type)
            {
                case boxStsd:
                    parsed = parseStsd(box.payload);
                    break;
                case boxStts:
                    parsed = parseStts(box.payload);
                    break;
                case boxCtts:
                    parsed = parseCtts(box.payload);
                    break;
                case boxStsc:
                    parsed = parseStsc(box.payload);
                    break;
                case boxStco:
                    parsed = parseChunkOffsets(box.payload, false);
                    break;
                case boxCo64:
                    parsed = parseChunkOffsets(box.payload, true);
                    break;
                case boxStsz:
                    parsed = parseStsz(box.payload);
                    break;
                case boxStss:
                    parsed = parseStss(box.payload);
                    break;
                default:
                    break;
            }

            if (!parsed)
                return false;
        }

        return info.codec != Mp4Codec::Unknown && !tables.stts.empty()
               && !tables.stsc.empty() && !tables.chunkOffsets.empty()
               && tables.sampleCount > 0;
    }

    bool parseStsd(Span<const std::uint8_t> payload)
    {
        auto reader = BoxReader {payload};
        reader.skip(4);
        auto entryCount = reader.readU32();

        if (!reader.ok() || entryCount == 0)
            return false;

        auto entry = Box {};
        return nextBox(reader, entry) && parseSampleEntry(entry);
    }

    bool parseSampleEntry(const Box& entry)
    {
        auto isAvc = entry.type == fourcc("avc1") || entry.type == fourcc("avc3");
        auto isHevc = entry.type == fourcc("hvc1") || entry.type == fourcc("hev1");

        if ((!isAvc && !isHevc) || entry.payload.size() < visualSampleEntrySize)
            return false;

        auto reader = BoxReader {entry.payload};
        reader.skip(24);
        info.width = reader.readU16();
        info.height = reader.readU16();

        auto config = Box {};
        auto configType = isAvc ? fourcc("avcC") : fourcc("hvcC");

        if (!findChild(
                entry.payload.subspan(visualSampleEntrySize), configType, config))
            return false;

        info.codecConfig.assign(config.payload.begin(), config.payload.end());
        info.codec = isAvc ? Mp4Codec::H264 : Mp4Codec::Hevc;
        info.colour = parseColour(entry.payload.subspan(visualSampleEntrySize));
        return true;
    }

    static std::optional<Mp4Colour>
        parseColour(Span<const std::uint8_t> sampleEntryBoxes)
    {
        auto colr = Box {};

        if (!findChild(sampleEntryBoxes, boxColr, colr))
            return {};

        auto reader = BoxReader {colr.payload};
        auto type = reader.readU32();
        auto hasRange = type == fourcc("nclx");

        if (!hasRange && type != fourcc("nclc"))
            return {};

        reader.skip(4);

        auto colour = Mp4Colour {};
        colour.matrix = reader.readU16();
        colour.fullRange = hasRange && (reader.readU8() & 0x80) != 0;

        if (!reader.ok())
            return {};

        return colour;
    }

    bool parseStts(Span<const std::uint8_t> payload)
    {
        auto reader = BoxReader {payload};
        reader.skip(4);
        auto entryCount = reader.readU32();

        if (!reader.ok() || !tableFits(reader, entryCount, 8))
            return false;

        tables.stts.reserve(static_cast<int>(entryCount));

        for (auto i = std::uint32_t {0}; i < entryCount; ++i)
        {
            auto count = reader.readU32();
            auto delta = reader.readU32();
            tables.stts.push_back({count, delta});
        }

        return reader.ok();
    }

    bool parseCtts(Span<const std::uint8_t> payload)
    {
        auto reader = BoxReader {payload};
        auto isSigned = reader.readU8() == 1;
        reader.skip(3);
        auto entryCount = reader.readU32();

        if (!reader.ok() || !tableFits(reader, entryCount, 8))
            return false;

        tables.ctts.reserve(static_cast<int>(entryCount));

        for (auto i = std::uint32_t {0}; i < entryCount; ++i)
        {
            auto count = reader.readU32();
            auto offset = isSigned ? std::int64_t {reader.readS32()}
                                   : std::int64_t {reader.readU32()};
            tables.ctts.push_back({count, offset});
        }

        tables.hasCtts = true;
        return reader.ok();
    }

    bool parseStsc(Span<const std::uint8_t> payload)
    {
        auto reader = BoxReader {payload};
        reader.skip(4);
        auto entryCount = reader.readU32();

        if (!reader.ok() || !tableFits(reader, entryCount, 12))
            return false;

        tables.stsc.reserve(static_cast<int>(entryCount));

        for (auto i = std::uint32_t {0}; i < entryCount; ++i)
        {
            auto firstChunk = reader.readU32();
            auto samplesPerChunk = reader.readU32();
            auto descriptionIndex = reader.readU32();

            if (descriptionIndex != 1)
                info.unsupportedFeature = "more than one sample description";

            tables.stsc.push_back({firstChunk, samplesPerChunk});
        }

        return reader.ok();
    }

    bool parseChunkOffsets(Span<const std::uint8_t> payload, bool is64Bit)
    {
        auto reader = BoxReader {payload};
        reader.skip(4);
        auto entryCount = reader.readU32();
        auto entrySize = is64Bit ? std::uint64_t {8} : std::uint64_t {4};

        if (!reader.ok() || !tableFits(reader, entryCount, entrySize))
            return false;

        tables.chunkOffsets.reserve(static_cast<int>(entryCount));

        for (auto i = std::uint32_t {0}; i < entryCount; ++i)
            tables.chunkOffsets.push_back(
                is64Bit ? reader.readU64() : std::uint64_t {reader.readU32()});

        return reader.ok();
    }

    bool parseStsz(Span<const std::uint8_t> payload)
    {
        auto reader = BoxReader {payload};
        reader.skip(4);
        tables.constantSampleSize = reader.readU32();
        tables.sampleCount = reader.readU32();

        if (!reader.ok() || tables.sampleCount > maxTableEntries)
            return false;

        if (tables.constantSampleSize == 0)
        {
            if (!tableFits(reader, tables.sampleCount, 4))
                return false;

            tables.sampleSizes.reserve(static_cast<int>(tables.sampleCount));

            for (auto i = std::uint32_t {0}; i < tables.sampleCount; ++i)
                tables.sampleSizes.push_back(reader.readU32());
        }

        return reader.ok();
    }

    bool parseStss(Span<const std::uint8_t> payload)
    {
        auto reader = BoxReader {payload};
        reader.skip(4);
        auto entryCount = reader.readU32();

        if (!reader.ok() || !tableFits(reader, entryCount, 4))
            return false;

        tables.syncSamples.reserve(static_cast<int>(entryCount));

        for (auto i = std::uint32_t {0}; i < entryCount; ++i)
            tables.syncSamples.push_back(reader.readU32());

        tables.hasStss = true;
        return reader.ok();
    }

    Mp4TrackInfo info;
    Mp4AudioInfo audio;
    Mp4TrackTables tables;
    Mp4Edit edit;

    // 0 when the file does not say.
    std::uint32_t movieTimescale = 0;
};

bool stscEntriesAreOrdered(const Mp4TrackTables& tables)
{
    auto chunkCount = static_cast<std::uint32_t>(tables.chunkOffsets.size());

    for (auto i = 0; i < tables.stsc.size(); ++i)
    {
        auto& entry = tables.stsc[i];

        if (entry.firstChunk == 0 || entry.firstChunk > chunkCount)
            return false;

        if (i > 0 && entry.firstChunk <= tables.stsc[i - 1].firstChunk)
            return false;
    }

    return true;
}

bool resolveSampleRanges(const Mp4TrackTables& tables,
                         std::uint64_t fileSize,
                         Vector<Mp4Sample>& out)
{
    if (!stscEntriesAreOrdered(tables))
        return false;

    if (tables.constantSampleSize != 0
        && tables.sampleCount > fileSize / tables.constantSampleSize)
        return false;

    auto sampleSizeAt = [&](std::uint32_t index)
    {
        return tables.constantSampleSize != 0
                   ? tables.constantSampleSize
                   : tables.sampleSizes[static_cast<int>(index)];
    };

    auto chunkCount = static_cast<std::uint32_t>(tables.chunkOffsets.size());
    out.reserve(static_cast<int>(tables.sampleCount));
    auto sampleIndex = std::uint32_t {0};

    for (auto entryIndex = 0; entryIndex < tables.stsc.size(); ++entryIndex)
    {
        auto& entry = tables.stsc[entryIndex];
        auto lastChunk = entryIndex + 1 < tables.stsc.size()
                             ? tables.stsc[entryIndex + 1].firstChunk - 1
                             : chunkCount;

        for (auto chunk = entry.firstChunk; chunk <= lastChunk; ++chunk)
        {
            auto offset = tables.chunkOffsets[static_cast<int>(chunk - 1)];

            for (auto i = std::uint32_t {0};
                 i < entry.samplesPerChunk && sampleIndex < tables.sampleCount;
                 ++i, ++sampleIndex)
            {
                auto size = std::uint64_t {sampleSizeAt(sampleIndex)};

                if (offset > fileSize || size > fileSize - offset)
                    return false;

                auto sample = Mp4Sample {};
                sample.byteRange = {offset, size};
                out.push_back(sample);
                offset += size;
            }
        }
    }

    return static_cast<std::uint32_t>(out.size()) == tables.sampleCount;
}

bool applyTimestamps(const Mp4TrackTables& tables, Vector<Mp4Sample>& out)
{
    auto decodeTime = std::int64_t {0};
    auto sttsIndex = 0;
    auto sttsUsed = std::uint32_t {0};

    for (auto& sample: out)
    {
        while (sttsIndex < tables.stts.size()
               && sttsUsed == tables.stts[sttsIndex].count)
        {
            ++sttsIndex;
            sttsUsed = 0;
        }

        if (sttsIndex == tables.stts.size())
            return false;

        sample.decodeTime = decodeTime;
        sample.duration = tables.stts[sttsIndex].delta;
        decodeTime += sample.duration;
        ++sttsUsed;
    }

    if (!tables.hasCtts)
    {
        for (auto& sample: out)
            sample.presentationTime = sample.decodeTime;

        return true;
    }

    auto cttsIndex = 0;
    auto cttsUsed = std::uint32_t {0};

    for (auto& sample: out)
    {
        while (cttsIndex < tables.ctts.size()
               && cttsUsed == tables.ctts[cttsIndex].count)
        {
            ++cttsIndex;
            cttsUsed = 0;
        }

        if (cttsIndex == tables.ctts.size())
            return false;

        sample.presentationTime = sample.decodeTime + tables.ctts[cttsIndex].offset;
        ++cttsUsed;
    }

    return true;
}

// Moves the samples from the media's timeline to the movie's.
bool applyEdit(const Mp4Edit& edit,
               std::uint32_t movieTimescale,
               Mp4TrackInfo& info,
               Vector<Mp4Sample>& out)
{
    // Doubles hold every time below this exactly.
    constexpr auto latestTime = 9.0e15;

    if (movieTimescale == 0 && edit.delay > 0)
        return false;

    auto toTrackTime = [&](std::uint64_t movieTime)
    {
        return static_cast<double>(movieTime) * info.timescale
               / std::max(movieTimescale, 1u);
    };

    auto delay = std::round(toTrackTime(edit.delay));
    auto end = std::round(toTrackTime(edit.delay) + toTrackTime(edit.shownDuration));
    auto mediaStart = static_cast<double>(edit.mediaStart);

    if (end > latestTime || std::abs(mediaStart) > latestTime)
        return false;

    auto shift = static_cast<std::int64_t>(delay - mediaStart);

    for (auto& sample: out)
        sample.presentationTime += shift;

    if (movieTimescale != 0 && edit.shownDuration > 0)
        info.presentationEnd = static_cast<std::int64_t>(end);

    return true;
}

bool markKeyframes(const Mp4TrackTables& tables, Vector<Mp4Sample>& out)
{
    if (!tables.hasStss)
    {
        for (auto& sample: out)
            sample.keyframe = true;

        return true;
    }

    auto sampleCount = static_cast<std::uint32_t>(out.size());

    for (auto syncSample: tables.syncSamples)
    {
        if (syncSample == 0 || syncSample > sampleCount)
            return false;

        out[static_cast<int>(syncSample - 1)].keyframe = true;
    }

    return true;
}
} // namespace

bool Mp4Demuxer::open(const FilePath& path)
{
    file.emplace(path);

    if (!file->isValid() || !parse(file->bytes()))
    {
        file.reset();
        return false;
    }

    return true;
}

bool Mp4Demuxer::parse(Span<const std::uint8_t> fileBytes)
{
    valid = false;
    trackInfo = {};
    audioInfo = {};
    sampleList.clear();
    fileData = {};

    auto parser = Mp4TrackParser {};

    if (!parser.parseFile(fileBytes))
        return false;

    auto samples = Vector<Mp4Sample> {};

    if (!resolveSampleRanges(parser.tables, fileBytes.getSize(), samples)
        || !applyTimestamps(parser.tables, samples)
        || !applyEdit(parser.edit, parser.movieTimescale, parser.info, samples)
        || !markKeyframes(parser.tables, samples))
        return false;

    trackInfo = std::move(parser.info);
    audioInfo = parser.audio;
    sampleList = std::move(samples);
    fileData = fileBytes;
    valid = true;
    return true;
}

Span<const std::uint8_t> Mp4Demuxer::sampleBytes(int index) const
{
    if (index < 0 || index >= sampleList.size())
        return {};

    auto& range = sampleList[index].byteRange;

    if (range.end() > fileData.getSize())
        return {};

    return fileData.subspan(range.start, range.length);
}

double Mp4Demuxer::toSeconds(std::int64_t timeUnits) const
{
    if (trackInfo.timescale == 0)
        return 0.0;

    return static_cast<double>(timeUnits) / trackInfo.timescale;
}
} // namespace eacp::Video
