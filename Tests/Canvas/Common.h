#pragma once

#include <eacp/Canvas/AlphaCanvas.h>
#include <eacp/Core/Core.h>
#include <eacp/Core/Utils/Environment.h>
#include <NanoTest/NanoTest.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <sstream>
#include <string>

namespace CanvasTesting
{
using namespace eacp;
using namespace eacp::Canvas;

struct Record
{
    int width = 0;
    int height = 0;
    int channels = 0;
    std::string bytes;
};

using Records = std::map<std::string, Record>;

inline std::uint32_t readLittleEndian32(const std::string& data, std::size_t offset)
{
    auto value = std::uint32_t {0};

    for (auto i = 0; i < 4; ++i)
        value |= (std::uint32_t) (std::uint8_t) data[offset + i] << (8 * i);

    return value;
}

// Empty when the file is missing or not a reference file.
inline Records readRecords(const FilePath& path)
{
    auto records = Records {};

    if (!Files::isFile(path))
        return records;

    auto data = Files::readFile(path);
    auto magic = std::string_view {"ECGO0001"};

    if (!data.starts_with(magic))
        return records;

    auto offset = magic.size();

    while (offset + 4 <= data.size())
    {
        auto nameLength = readLittleEndian32(data, offset);
        offset += 4;
        auto name = data.substr(offset, nameLength);
        offset += nameLength;

        auto record = Record {};
        record.width = (int) readLittleEndian32(data, offset);
        record.height = (int) readLittleEndian32(data, offset + 4);
        record.channels = (int) readLittleEndian32(data, offset + 8);
        auto byteCount = readLittleEndian32(data, offset + 12);
        offset += 16;
        record.bytes = data.substr(offset, byteCount);
        offset += byteCount;
        records[name] = std::move(record);
    }

    return records;
}

struct Scene
{
    std::string name;
    int width = 0;
    int height = 0;
    std::string format;
    Vector<Vector<std::string>> commands;
};

inline Vector<std::string> wordsOf(const std::string& line)
{
    auto words = Vector<std::string> {};
    auto stream = std::istringstream {line};

    for (auto word = std::string {}; stream >> word;)
        words.add(word);

    return words;
}

inline Vector<Scene> readScenes(const FilePath& path)
{
    auto scenes = Vector<Scene> {};

    if (!Files::isFile(path))
        return scenes;

    auto stream = std::istringstream {Files::readFile(path)};

    for (auto line = std::string {}; std::getline(stream, line);)
    {
        auto words = wordsOf(line);

        if (words.empty())
            continue;

        if (words[0] == "scene" && words.size() >= 5)
        {
            auto& scene = scenes.create();
            scene.name = words[1];
            scene.width = std::atoi(words[2].c_str());
            scene.height = std::atoi(words[3].c_str());
            scene.format = words[4];
        }
        else if (!scenes.empty())
            scenes.back().commands.add(std::move(words));
    }

    return scenes;
}

// A path's elements as the oracle writes them: one "m", "l", "q", "c" or "z"
// a line.
inline Path parsePath(const std::string& text)
{
    auto path = Path {};
    auto stream = std::istringstream {text};

    for (auto line = std::string {}; std::getline(stream, line);)
    {
        auto words = wordsOf(line);

        if (words.empty())
            continue;

        auto point = [&](int i)
        {
            return Point {std::strtod(words[i].c_str(), nullptr),
                          std::strtod(words[i + 1].c_str(), nullptr)};
        };

        if (words[0] == "m")
            path.moveTo(point(1));
        else if (words[0] == "l")
            path.lineTo(point(1));
        else if (words[0] == "q")
            path.quadTo(point(1), point(3));
        else if (words[0] == "c")
            path.cubicTo(point(1), point(3), point(5));
        else if (words[0] == "z")
            path.close();
    }

    return path;
}

// The outline the oracle recorded for a glyph at a size of 2048:
// "outline/<font file>/<glyph>", else "outline/<glyph>".
inline std::optional<Path> recordedOutline(const Records& records,
                                           const std::string& fontFile,
                                           const std::string& glyph)
{
    for (const auto& name: {"outline/" + fontFile + "/" + glyph, "outline/" + glyph})
        if (auto found = records.find(name);
            found != records.end() && found->second.width == 0)
            return parsePath(found->second.bytes);

    return std::nullopt;
}

// The heights the oracle recorded for a font at a size of 2048, as
// "zones/<font file>".
inline std::optional<GlyphZones> recordedZones(const Records& records,
                                               const std::string& fontFile)
{
    auto found = records.find("zones/" + fontFile);

    if (found == records.end() || found->second.width != 0)
        return std::nullopt;

    auto zones = GlyphZones {};
    auto text = std::string {found->second.bytes.begin(), found->second.bytes.end()};
    auto stream = std::istringstream {text};

    for (auto line = std::string {}; std::getline(stream, line);)
    {
        auto words = wordsOf(line);

        if (words.size() != 2)
            continue;

        auto value = std::strtod(words[1].c_str(), nullptr);

        if (words[0] == "xHeightTop")
            zones.xHeightTop = value;
        else if (words[0] == "capTop")
            zones.capTop = value;
        else if (words[0] == "fontTop")
            zones.fontTop = value;
    }

    if (zones.xHeightTop <= 0.0 || zones.capTop <= 0.0)
        return std::nullopt;

    return zones;
}

struct TextState
{
    std::string fontFile;
    GlyphStyle style;
    bool subpixel = false;
    bool opaqueInk = true;
};

// Draws a scene's commands on any canvas with AlphaCanvas's calls; false when
// the scene uses what AlphaCanvas lacks. Glyphs take their outlines from
// `records`.
template <typename CanvasType>
bool replayOn(CanvasType& canvas, const Scene& scene, const Records& records)
{
    auto path = Path {};
    auto text = TextState {};

    for (const auto& words: scene.commands)
    {
        auto number = [&](int i) { return std::strtod(words[i].c_str(), nullptr); };
        auto point = [&](int i) { return Point {number(i), number(i + 1)}; };
        auto rect = [&](int i)
        { return Rect {number(i), number(i + 1), number(i + 2), number(i + 3)}; };

        const auto& command = words[0];

        if (command == "m")
            path.moveTo(point(1));
        else if (command == "l")
            path.lineTo(point(1));
        else if (command == "q")
            path.quadTo(point(1), point(3));
        else if (command == "c")
            path.cubicTo(point(1), point(3), point(5));
        else if (command == "z")
            path.close();
        else if (command == "rect")
            path.addRect(rect(1));
        else if (command == "ellipse")
            path.addEllipse(rect(1));
        else if (command == "rrect")
            path.addRoundedRect(rect(1), number(5), number(6));
        else if (command == "fill" || command == "eofill")
        {
            canvas.fill(path,
                        command == "fill" ? FillRule::nonZero : FillRule::evenOdd);
            path.clear();
        }
        else if (command == "clip" || command == "eoclip")
        {
            canvas.clip(path,
                        command == "clip" ? FillRule::nonZero : FillRule::evenOdd);
            path.clear();
        }
        else if (command == "fillrect")
            canvas.fillRect(rect(1));
        else if (command == "save")
            canvas.save();
        else if (command == "restore")
            canvas.restore();
        else if (command == "font" || command == "fontnamed")
        {
            text.fontFile = words[1];
            text.style.size = number(2);
            text.style.zones = recordedZones(records, text.fontFile);
        }
        else if (command == "smooth")
            text.style.smoothing = number(1) != 0.0;
        else if (command == "subpixel")
            text.subpixel = number(1) != 0.0;
        else if (command == "fillcolor")
        {
            text.style.smoothingLevel =
                smoothingLevelOf(number(1), number(2), number(3));
            text.opaqueInk = number(4) == 1.0;
        }
        else if (command == "glyph")
        {
            auto outline = recordedOutline(records, text.fontFile, words[1]);

            if (!outline || !text.subpixel || !text.opaqueInk)
                return false;

            canvas.fillGlyph(*outline, text.style, point(2));
        }
        else if (command.ends_with("info"))
            continue;
        else
            return false;
    }

    return true;
}

// The bitmap a scene draws, or nullopt when it uses what AlphaCanvas lacks.
inline std::optional<Mask> replay(const Scene& scene, const Records& records = {})
{
    if (scene.format != "alpha")
        return std::nullopt;

    auto canvas = AlphaCanvas {scene.width, scene.height};

    if (!replayOn(canvas, scene, records))
        return std::nullopt;

    return canvas.getMask();
}

struct GroupResult
{
    int images = 0;
    int exactImages = 0;
    int unsupported = 0;
    int missing = 0;
    std::int64_t pixels = 0;
    std::int64_t differingPixels = 0;
    int worstDifference = 0;
};

inline bool isInGroup(const std::string& name, const std::string& group)
{
    return name == group || name.starts_with(group + "/");
}

inline GroupResult compareGroup(const Vector<Scene>& scenes,
                                const Records& records,
                                const std::string& group)
{
    auto result = GroupResult {};

    for (const auto& scene: scenes)
    {
        if (!isInGroup(scene.name, group))
            continue;

        auto found = records.find(scene.name);

        if (found == records.end() || found->second.channels != 1)
        {
            ++result.missing;
            continue;
        }

        auto mask = replay(scene, records);

        if (!mask)
        {
            ++result.unsupported;
            continue;
        }

        const auto& expected = found->second;
        auto differing = 0;

        for (auto i = 0; i < mask->pixels.size(); ++i)
        {
            auto difference = std::abs((int) mask->pixels[i]
                                       - (int) (std::uint8_t) expected.bytes[i]);
            differing += difference != 0 ? 1 : 0;
            result.worstDifference = std::max(result.worstDifference, difference);
        }

        ++result.images;
        result.exactImages += differing == 0 ? 1 : 0;
        result.pixels += mask->pixels.size();
        result.differingPixels += differing;
    }

    return result;
}

inline std::string describe(const std::string& group, const GroupResult& r)
{
    auto percent =
        r.pixels == 0 ? 0.0 : 100.0 * (double) r.differingPixels / (double) r.pixels;
    return Strings::format("{}: {} images, {} exact, {} of {} pixels differ "
                           "({:.4f}%), worst {}/255",
                           group,
                           r.images,
                           r.exactImages,
                           r.differingPixels,
                           r.pixels,
                           percent,
                           r.worstDifference);
}

// The directory named by the environment variable, else the one CMake was given.
inline std::optional<FilePath> dataDirectory(std::string_view variable,
                                             std::string_view configured)
{
    auto fromEnvironment = getEnvValue(variable);
    auto chosen =
        fromEnvironment.empty() ? std::string {configured} : fromEnvironment;

    if (chosen.empty() || !Files::isDirectory(chosen))
        return std::nullopt;

    return FilePath {chosen};
}

inline void reportSkipped(const std::string& test, const std::string& why)
{
    Console::print("[SKIPPED] " + test + ": " + why);
}

// The cases of one group: either every image exact, or the measured bounds of
// an approximate match.
struct Expectation
{
    std::string group;
    bool exact = true;
    std::int64_t maxDifferingPixels = 0;
    int maxDifference = 0;
    std::string why = {};
};

inline void checkExpectation(const Vector<Scene>& scenes,
                             const Records& records,
                             const Expectation& expectation)
{
    auto result = compareGroup(scenes, records, expectation.group);
    auto label = std::string {expectation.exact ? "exact" : "approximate"};

    if (!expectation.why.empty())
        label += ", " + expectation.why;

    Console::print(
        Strings::format("[{}] {}", label, describe(expectation.group, result)));

    nano::check(result.images > 0, "the group has images");
    nano::check(result.missing == 0, "every scene has a record");
    nano::check(result.unsupported == 0, "every scene replays");

    if (expectation.exact)
    {
        nano::check(result.differingPixels == 0, "every pixel matches");
        return;
    }

    nano::check(result.differingPixels <= expectation.maxDifferingPixels,
                "differing pixels within the measured bound");
    nano::check(result.worstDifference <= expectation.maxDifference,
                "worst difference within the measured bound");
}
} // namespace CanvasTesting
