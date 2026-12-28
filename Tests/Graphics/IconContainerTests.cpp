#include "ImagePatterns.h"

#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/Graphics/IconTool/IconContainers.h>

#include <map>

namespace IconContainerTests
{
using namespace nano;
using eacp::Graphics::Image;
using eacp::Graphics::ImageData;
using ImagePatterns::makeOpaquePattern;

struct IcnsEntry
{
    std::string type;
    ImageData data;
};

using IcnsEntries = eacp::Vector<IcnsEntry>;

constexpr auto headerSize = std::size_t {8};

std::size_t readBE32(const std::string& bytes, std::size_t offset)
{
    auto value = std::size_t {0};
    for (auto i = std::size_t {0}; i < 4; ++i)
        value = value << 8 | static_cast<std::uint8_t>(bytes[offset + i]);
    return value;
}

IcnsEntries writtenIcns(const Image& source)
{
    auto file = eacp::TemporaryFile {".icns"};
    eacp::Graphics::Icons::writeIcns(source, file.path());
    const auto bytes = eacp::Files::readFile(file.path());

    auto entries = IcnsEntries {};
    auto offset = headerSize;
    while (offset + headerSize <= bytes.size())
    {
        const auto size = readBE32(bytes, offset + 4);
        if (size < headerSize || size > bytes.size() - offset)
            break;

        auto entry = IcnsEntry {bytes.substr(offset, 4), {}};
        for (auto i = offset + headerSize; i < offset + size; ++i)
            entry.data.add(static_cast<std::uint8_t>(bytes[i]));

        entries.add(std::move(entry));
        offset += size;
    }

    check(offset == bytes.size());
    return entries;
}

// The entry types macOS reads as PNG, by the side of the image in pixels.
const std::map<std::string, int>& pngEntrySides()
{
    static const auto sides = std::map<std::string, int> {{"ic07", 128},
                                                          {"ic08", 256},
                                                          {"ic09", 512},
                                                          {"ic10", 1024},
                                                          {"ic11", 32},
                                                          {"ic12", 64},
                                                          {"ic13", 256},
                                                          {"ic14", 512}};
    return sides;
}

void checkEntriesShow(const IcnsEntries& entries, const Image& source)
{
    for (const auto& entry: entries)
    {
        const auto side = pngEntrySides().find(entry.type);
        check(side != pngEntrySides().end());
        if (side == pngEntrySides().end())
            continue;

        check(Image::decode(entry.data)
              == eacp::Graphics::Icons::downscaleTo(source, side->second));
    }
}

auto tIcnsEntriesArePng = test("IconContainers/icnsUsesOnlyPngEntryTypes") = []
{
    const auto source = makeOpaquePattern(128, 128);
    const auto entries = writtenIcns(source);

    check(entries.size() == 3);
    checkEntriesShow(entries, source);
};

auto tIcnsFromTinySource = test("IconContainers/icnsFromTinySourceHasAnEntry") = []
{
    const auto source = makeOpaquePattern(16, 16);
    const auto entries = writtenIcns(source);

    check(entries.size() == 1);
    checkEntriesShow(entries, source);
};
} // namespace IconContainerTests
