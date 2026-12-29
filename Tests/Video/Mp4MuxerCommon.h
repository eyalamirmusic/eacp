#pragma once

#include "Common.h"

#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/Video/Demux/Mp4Demuxer.h>
#include <eacp/Video/Mux/Mp4Muxer.h>

namespace Mp4MuxerTests
{
using namespace eacp;

using Bytes = Vector<std::uint8_t>;
using ByteSpan = Span<const std::uint8_t>;

inline const auto testSps = Bytes {0x67, 0x42, 0xC0, 0x1E, 0x95, 0xA0};
inline const auto testPps = Bytes {0x68, 0xCE, 0x3C, 0x80};
inline const auto stereo48kConfig = Bytes {0x11, 0x90};

inline Bytes startCode3()
{
    return {0, 0, 1};
}

inline Bytes startCode4()
{
    return {0, 0, 0, 1};
}

inline Bytes joined(std::initializer_list<Bytes> parts)
{
    auto out = Bytes {};

    for (auto& part: parts)
        out.addFrom(part);

    return out;
}

inline Bytes makeNal(std::uint8_t header, std::uint8_t fill, int size)
{
    auto nal = Bytes {};
    nal.resize(size, fill);
    nal[0] = header;
    return nal;
}

inline Bytes idrNal(std::uint8_t fill, int size = 40)
{
    return makeNal(0x65, fill, size);
}

inline Bytes deltaNal(std::uint8_t fill, int size = 20)
{
    return makeNal(0x41, fill, size);
}

inline Bytes keyframeUnit(const Bytes& nal)
{
    return joined({startCode4(), testSps, startCode4(), testPps, startCode4(), nal});
}

inline Bytes deltaUnit(const Bytes& nal)
{
    return joined({startCode4(), nal});
}

inline Bytes lengthPrefixed(const Bytes& nal)
{
    auto size = nal.size();
    return joined({{static_cast<std::uint8_t>(size >> 24),
                    static_cast<std::uint8_t>(size >> 16),
                    static_cast<std::uint8_t>(size >> 8),
                    static_cast<std::uint8_t>(size)},
                   nal});
}

inline bool appendVideo(Video::Mp4Muxer& muxer,
                        const Bytes& accessUnit,
                        std::int64_t presentationTime,
                        std::uint32_t duration)
{
    return muxer.appendVideo(accessUnit, presentationTime, duration);
}

inline Video::Mp4MuxerSpec videoSpec()
{
    return {.video = {.width = 640, .height = 360, .timescale = 1000}};
}

inline Video::Mp4MuxerSpec videoAndAudioSpec()
{
    auto spec = videoSpec();
    spec.audio = Video::Mp4AudioTrackSpec {stereo48kConfig};
    return spec;
}

inline bool sameBytes(ByteSpan a, const Bytes& b)
{
    return std::ranges::equal(a, b);
}

inline std::uint64_t readBE(ByteSpan bytes, int offset, int count)
{
    auto value = std::uint64_t {0};

    for (auto byte: bytes.subspan(offset, count))
        value = value << 8 | byte;

    return value;
}

struct FileBox
{
    std::string type;
    ByteSpan payload;
};

inline Vector<FileBox> boxesIn(ByteSpan bytes)
{
    auto boxes = Vector<FileBox> {};
    auto offset = 0;

    while (offset + 8 <= bytes.size())
    {
        auto size = readBE(bytes, offset, 4);
        auto headerSize = 8;

        if (size == 1)
        {
            size = readBE(bytes, offset + 8, 8);
            headerSize = 16;
        }

        if (size < (std::uint64_t) headerSize
            || size > (std::uint64_t) (bytes.size() - offset))
            break;

        auto* type = reinterpret_cast<const char*>(bytes.data() + offset + 4);
        boxes.push_back(
            {std::string {type, 4},
             bytes.subspan(offset + headerSize, (int) size - headerSize)});
        offset += (int) size;
    }

    return boxes;
}

// An empty payload when the path leads nowhere.
inline ByteSpan boxAt(ByteSpan parent, std::initializer_list<std::string_view> path)
{
    for (auto type: path)
    {
        auto next = ByteSpan {};

        for (auto& box: boxesIn(parent))
            if (box.type == type && next.empty())
                next = box.payload;

        parent = next;
    }

    return parent;
}

struct MuxedFile
{
    bool load() { return demuxer.open(file.path()) && readContents(); }

    bool readContents()
    {
        contents = Files::readFile(file.path());
        return !contents.empty();
    }

    ByteSpan bytes() const { return Strings::asBytes(contents); }

    ByteSpan track(int index) const
    {
        auto tracks = Vector<ByteSpan> {};

        for (auto& box: boxesIn(boxAt(bytes(), {"moov"})))
            if (box.type == "trak")
                tracks.push_back(box.payload);

        return index < tracks.size() ? tracks[index] : ByteSpan {};
    }

    ByteSpan sampleTable(int trackIndex, std::string_view type) const
    {
        return boxAt(track(trackIndex), {"mdia", "minf", "stbl", type});
    }

    TemporaryFile file {".mp4"};
    Video::Mp4Muxer muxer;
    Video::Mp4Demuxer demuxer;
    std::string contents;
};
} // namespace Mp4MuxerTests
