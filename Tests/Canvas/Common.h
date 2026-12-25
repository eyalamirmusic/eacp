#pragma once

#include <eacp/Canvas/AlphaCanvas.h>
#include <eacp/Canvas/ColorCanvas.h>
#include <eacp/Core/Core.h>
#include <eacp/Core/Utils/Environment.h>
#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <type_traits>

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
// "zones/<font file>", with the optional lines "fit 2" and "knotWidth <em
// fraction>".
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
        else if (words[0] == "fit")
            zones.fit = value == 2.0 ? GlyphFit::second : GlyphFit::first;
        else if (words[0] == "knotWidth")
            zones.knotWidth = value;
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

template <typename CanvasType>
concept PaintsInColor = requires(CanvasType canvas) {
    canvas.setFillColor(0.0, 0.0, 0.0, 1.0);
    canvas.setAlpha(1.0);
    canvas.setBlendMode(BlendMode::normal);
};

template <typename CanvasType>
concept PaintsGradients = requires(CanvasType canvas) {
    canvas.drawLinearGradient(Vector<GradientStop> {},
                              Point {},
                              Point {},
                              GradientExtent {},
                              Transform {});
};

// Whether a canvas drew a gradient or a layer: one that may refuse returns false
// for it, having drawn nothing.
template <typename Draw>
bool wasDrawn(Draw&& draw)
{
    if constexpr (std::is_same_v<std::invoke_result_t<Draw>, bool>)
        return draw();
    else
    {
        draw();
        return true;
    }
}

// A scene's gradient as the oracle reads it: a count, then location and sRGB
// with alpha per stop, starting at words[first].
inline std::optional<Vector<GradientStop>>
    gradientStops(const Vector<std::string>& words, int first)
{
    if ((int) words.size() <= first)
        return std::nullopt;

    auto count = (int) std::strtod(words[first].c_str(), nullptr);

    if (count < 0 || (int) words.size() < first + 1 + 5 * count)
        return std::nullopt;

    auto stops = Vector<GradientStop> {};

    for (auto i = 0; i < count; ++i)
    {
        auto part = [&](int p)
        { return std::strtod(words[first + 1 + 5 * i + p].c_str(), nullptr); };
        stops.add({part(0), part(1), part(2), part(3), part(4)});
    }

    return stops;
}

inline GradientExtent gradientExtentNamed(int options)
{
    return {(options & 1) != 0, (options & 2) != 0};
}

template <typename CanvasType>
concept Strokes = requires(CanvasType canvas, Path path) {
    canvas.stroke(path, StrokeStyle {}, Transform {});
};

template <typename CanvasType>
concept StrokesInColor =
    requires(CanvasType canvas) { canvas.setStrokeColor(0.0, 0.0, 0.0, 1.0); };

template <typename CanvasType>
concept DrawsLayers = requires(CanvasType canvas) {
    canvas.beginLayer();
    canvas.beginLayer(Rect {});
    canvas.endLayer();
};

inline bool isLayerCommand(const std::string& command)
{
    return command == "layer" || command == "layerrect" || command == "endlayer";
}

inline bool usesLayers(const Scene& scene)
{
    return std::any_of(scene.commands.begin(),
                       scene.commands.end(),
                       [](const auto& words) { return isLayerCommand(words[0]); });
}

template <typename CanvasType>
concept CastsShadows = requires(CanvasType canvas) {
    canvas.setShadow(Point {}, 0.0, 0.0, 0.0, 0.0, 1.0);
};

template <typename CanvasType>
concept DrawsImages = requires(CanvasType canvas) {
    canvas.setInterpolation(Interpolation::none);
    canvas.drawImage(ImageView {}, Rect {}, Transform {});
};

inline bool usesImages(const Scene& scene)
{
    return std::any_of(scene.commands.begin(),
                       scene.commands.end(),
                       [](const auto& words) { return words[0] == "image"; });
}

// CGInterpolationQuality's values.
inline std::optional<Interpolation> interpolationNamed(int quality)
{
    constexpr Interpolation qualities[] = {Interpolation::standard,
                                           Interpolation::none,
                                           Interpolation::low,
                                           Interpolation::high,
                                           Interpolation::medium};

    if (quality < 0 || quality >= (int) std::size(qualities))
        return std::nullopt;

    return qualities[quality];
}

struct TestImage
{
    ImageView view() const { return {bytes.data(), width, height, width * 4}; }

    int width = 0;
    int height = 0;
    Vector<std::uint8_t> bytes;
};

// The bytes Oracle-macOS.cpp's noiseBytes gives the same seed.
inline TestImage noiseImage(int width, int height, std::uint32_t seed, bool opaque)
{
    auto image = TestImage {width, height};
    image.bytes.resize(width * height * 4);

    for (auto i = 0; i < image.bytes.size(); ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        image.bytes[i] =
            opaque && i % 4 == 3 ? std::uint8_t {255} : (std::uint8_t) (seed >> 24);
    }

    return image;
}

// The bytes Oracle-macOS.cpp's rampBytes gives the same size.
inline TestImage rampImage(int width, int height)
{
    auto image = TestImage {width, height};
    image.bytes.reserve(width * height * 4);

    for (auto y = 0; y < height; ++y)
        for (auto x = 0; x < width; ++x)
            for (auto value: {x * 255 / std::max(width - 1, 1),
                              y * 255 / std::max(height - 1, 1),
                              (x * 7 + y * 13) & 255,
                              255 - ((x * y) & 127)})
                image.bytes.add((std::uint8_t) value);

    return image;
}

// "pixels w h rrggbbaa...", "noise w h seed opaque" or "ramp w h".
inline std::optional<TestImage> imageNamed(const Vector<std::string>& words)
{
    if (words.size() < 3)
        return std::nullopt;

    auto number = [&](int i) { return std::strtoul(words[i].c_str(), nullptr, 10); };
    auto width = (int) number(1);
    auto height = (int) number(2);

    if (words[0] == "ramp")
        return rampImage(width, height);

    if (words[0] == "noise" && words.size() == 5)
        return noiseImage(width, height, (std::uint32_t) number(3), number(4) != 0);

    if (words[0] != "pixels" || (int) words.size() != 3 + width * height)
        return std::nullopt;

    auto image = TestImage {width, height};

    for (auto i = 3; i < (int) words.size(); ++i)
    {
        auto rgba = std::strtoul(words[i].c_str(), nullptr, 16);

        for (auto shift: {24, 16, 8, 0})
            image.bytes.add((std::uint8_t) (rgba >> shift));
    }

    return image;
}

// The graphics state a scene's stroke commands set, saved and restored with the
// canvas's own.
struct StrokeState
{
    StrokeStyle style;
    Transform transform;
};

inline std::optional<LineCap> lineCapNamed(int cap)
{
    if (cap < 0 || cap > 2)
        return std::nullopt;

    return (LineCap) cap;
}

inline std::optional<LineJoin> lineJoinNamed(int join)
{
    if (join < 0 || join > 2)
        return std::nullopt;

    return (LineJoin) join;
}

// The path as CGContextReplacePathWithStrokedPath leaves it, in the bitmap's
// space.
inline Path strokedPath(const Path& path, const StrokeState& state)
{
    return transformed(strokeOutline(path, state.style), state.transform);
}

// The BlendMode of a CGBlendMode, 0 to 27.
inline std::optional<BlendMode> blendModeNamed(int mode)
{
    static constexpr BlendMode modes[] = {BlendMode::normal,
                                          BlendMode::multiply,
                                          BlendMode::screen,
                                          BlendMode::overlay,
                                          BlendMode::darken,
                                          BlendMode::lighten,
                                          BlendMode::colorDodge,
                                          BlendMode::colorBurn,
                                          BlendMode::softLight,
                                          BlendMode::hardLight,
                                          BlendMode::difference,
                                          BlendMode::exclusion,
                                          BlendMode::hue,
                                          BlendMode::saturation,
                                          BlendMode::color,
                                          BlendMode::luminosity,
                                          BlendMode::clear,
                                          BlendMode::copy,
                                          BlendMode::sourceIn,
                                          BlendMode::sourceOut,
                                          BlendMode::sourceAtop,
                                          BlendMode::destinationOver,
                                          BlendMode::destinationIn,
                                          BlendMode::destinationOut,
                                          BlendMode::destinationAtop,
                                          BlendMode::exclusiveOr,
                                          BlendMode::plusDarker,
                                          BlendMode::plusLighter};

    if (mode < 0 || mode >= (int) std::size(modes))
        return std::nullopt;

    return modes[mode];
}

// Draws a scene's commands on any canvas with AlphaCanvas's calls, and on one
// with ColorCanvas's the colour, alpha and blend commands too; false when the
// scene uses what the canvas lacks. Glyphs take their outlines from `records`.
template <typename CanvasType>
bool replayOn(CanvasType& canvas, const Scene& scene, const Records& records)
{
    auto path = Path {};
    auto text = TextState {};
    auto strokeState = StrokeState {};
    auto savedStrokeStates = Vector<StrokeState> {};
    auto image = TestImage {};
    auto inDevice = [&](const Path& userPath)
    { return transformed(userPath, strokeState.transform); };
    auto restoreStrokeState = [&]
    {
        if (savedStrokeStates.empty())
            return;

        strokeState = savedStrokeStates.back();
        savedStrokeStates.erase(savedStrokeStates.end() - 1,
                                savedStrokeStates.end());
    };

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
            canvas.fill(inDevice(path),
                        command == "fill" ? FillRule::nonZero : FillRule::evenOdd);
            path.clear();
        }
        else if (command == "clip" || command == "eoclip")
        {
            canvas.clip(inDevice(path),
                        command == "clip" ? FillRule::nonZero : FillRule::evenOdd);
            path.clear();
        }
        else if (command == "stroke")
        {
            if constexpr (Strokes<CanvasType>)
                canvas.stroke(path, strokeState.style, strokeState.transform);
            else if (auto device = deviceStroke(
                         path, strokeState.style, strokeState.transform))
            {
                if (device->thin)
                    return false;

                canvas.fill(device->outline, FillRule::nonZero);
            }

            path.clear();
        }
        else if (command == "strokedfill")
        {
            canvas.fill(strokedPath(path, strokeState), FillRule::nonZero);
            path.clear();
        }
        else if (command == "width")
            strokeState.style.width = number(1);
        else if (command == "cap" || command == "join")
        {
            auto cap = lineCapNamed((int) number(1));
            auto join = lineJoinNamed((int) number(1));

            if (!cap || !join)
                return false;

            if (command == "cap")
                strokeState.style.cap = *cap;
            else
                strokeState.style.join = *join;
        }
        else if (command == "miter")
            strokeState.style.miterLimit = number(1);
        else if (command == "dash")
        {
            strokeState.style.dashPhase = number(1);
            strokeState.style.dashes.clear();

            for (auto i = 0; i < (int) number(2); ++i)
                strokeState.style.dashes.add(number(3 + i));
        }
        else if (command == "ctm")
            strokeState.transform = strokeState.transform.after(
                {number(1), number(2), number(3), number(4), number(5), number(6)});
        else if (command == "fillrect")
        {
            if (!strokeState.transform.isIdentity())
                return false;

            canvas.fillRect(rect(1));
        }
        else if (command == "save")
        {
            canvas.save();
            savedStrokeStates.add(strokeState);
        }
        else if (command == "restore")
        {
            canvas.restore();
            restoreStrokeState();
        }
        else if (isLayerCommand(command))
        {
            if constexpr (DrawsLayers<CanvasType>)
            {
                if (command == "endlayer")
                {
                    if (!wasDrawn([&] { return canvas.endLayer(); }))
                        return false;

                    restoreStrokeState();
                    continue;
                }

                if (command == "layer")
                    canvas.beginLayer();
                else if (strokeState.transform.isIdentity())
                    canvas.beginLayer(rect(1));
                else
                    return false;

                savedStrokeStates.add(strokeState);
            }
            else
                return false;
        }
        else if (command == "shadow")
        {
            if constexpr (CastsShadows<CanvasType>)
                canvas.setShadow(
                    point(1), number(3), number(4), number(5), number(6), number(7));
            else
                return false;
        }
        else if (command == "pixels" || command == "noise" || command == "ramp")
        {
            auto named = imageNamed(words);

            if (!named)
                return false;

            image = std::move(*named);
        }
        else if (command == "interpolation")
        {
            auto quality = interpolationNamed((int) number(1));

            if (!quality)
                return false;

            if constexpr (DrawsImages<CanvasType>)
                canvas.setInterpolation(*quality);
        }
        else if (command == "image")
        {
            if constexpr (DrawsImages<CanvasType>)
            {
                if (!canvas.drawImage(image.view(), rect(1), strokeState.transform))
                    return false;
            }
            else
                return false;
        }
        else if (command == "strokecolor")
        {
            if constexpr (StrokesInColor<CanvasType>)
                canvas.setStrokeColor(number(1), number(2), number(3), number(4));
            else if (number(4) != 1.0)
                return false;
        }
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

            if constexpr (PaintsInColor<CanvasType>)
                canvas.setFillColor(number(1), number(2), number(3), number(4));
        }
        else if (command == "alpha" && PaintsInColor<CanvasType>)
        {
            if constexpr (PaintsInColor<CanvasType>)
                canvas.setAlpha(number(1));
        }
        else if (command == "blend" && PaintsInColor<CanvasType>)
        {
            auto mode = blendModeNamed((int) number(1));

            if (!mode)
                return false;

            if constexpr (PaintsInColor<CanvasType>)
                canvas.setBlendMode(*mode);
        }
        else if (command == "linear")
        {
            auto stops = gradientStops(words, 6);

            if (!stops)
                return false;

            if constexpr (PaintsGradients<CanvasType>)
            {
                auto drew = wasDrawn(
                    [&]
                    {
                        return canvas.drawLinearGradient(
                            *stops,
                            point(1),
                            point(3),
                            gradientExtentNamed((int) number(5)),
                            strokeState.transform);
                    });

                if (!drew)
                    return false;
            }
            else
                return false;
        }
        else if (command == "radial")
        {
            auto stops = gradientStops(words, 8);

            if (!stops)
                return false;

            if constexpr (PaintsGradients<CanvasType>)
            {
                auto drew = wasDrawn(
                    [&]
                    {
                        return canvas.drawRadialGradient(
                            *stops,
                            point(1),
                            number(3),
                            point(4),
                            number(6),
                            gradientExtentNamed((int) number(7)),
                            strokeState.transform);
                    });

                if (!drew)
                    return false;
            }
            else
                return false;
        }
        else if (command == "glyph")
        {
            auto outline = recordedOutline(records, text.fontFile, words[1]);
            auto inkFits = text.opaqueInk || PaintsInColor<CanvasType>;

            if (!outline || !text.subpixel || !inkFits
                || !strokeState.transform.isIdentity())
                return false;

            canvas.fillGlyph(*outline, text.style, point(2));
        }
        else if (command == "pathinfo" || command == "strokeinfo"
                 || command == "strokedinfo" || command == "dashinfo")
            path.clear();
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

inline bool isColorFormat(const std::string& format)
{
    return format == "rgba" || format == "opaque";
}

// The bitmap an rgba or opaque scene draws, or nullopt when it uses what
// ColorCanvas lacks.
inline std::optional<ColorBitmap>
    replayColor(const Scene& scene, const Records& records, BitmapAlpha alpha)
{
    if (!isColorFormat(scene.format))
        return std::nullopt;

    auto canvas = ColorCanvas {scene.width, scene.height, alpha};

    if (!replayOn(canvas, scene, records))
        return std::nullopt;

    return canvas.getBitmap();
}

inline std::optional<ColorBitmap> replayColor(const Scene& scene,
                                              const Records& records = {})
{
    auto alpha =
        scene.format == "opaque" ? BitmapAlpha::ignored : BitmapAlpha::premultiplied;
    return replayColor(scene, records, alpha);
}

// A bitmap's bytes as the oracle records them, one per channel.
inline Vector<std::uint8_t> bytesOf(const Mask& mask)
{
    return mask.pixels;
}

inline Vector<std::uint8_t> bytesOf(const ColorBitmap& bitmap)
{
    auto bytes = Vector<std::uint8_t> {};

    for (const auto& pixel: bitmap.pixels)
        for (auto channel: {pixel.r, pixel.g, pixel.b, pixel.a})
            bytes.add(channel);

    return bytes;
}

// The replayed bytes of any scene and their channel count, or nullopt when its
// canvas lacks something the scene uses.
inline std::optional<std::pair<Vector<std::uint8_t>, int>>
    replayBytes(const Scene& scene, const Records& records)
{
    if (isColorFormat(scene.format))
    {
        if (auto bitmap = replayColor(scene, records))
            return std::pair {bytesOf(*bitmap), 4};

        return std::nullopt;
    }

    if (auto mask = replay(scene, records))
        return std::pair {bytesOf(*mask), 1};

    return std::nullopt;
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
        auto channels = isColorFormat(scene.format) ? 4 : 1;

        if (found == records.end() || found->second.channels != channels)
        {
            ++result.missing;
            continue;
        }

        auto replayed = replayBytes(scene, records);

        if (!replayed)
        {
            ++result.unsupported;
            continue;
        }

        const auto& bytes = replayed->first;
        const auto& expected = found->second;
        auto differing = 0;

        for (auto i = 0; i < bytes.size(); i += channels)
        {
            auto pixelDiffers = false;

            for (auto c = i; c < i + channels; ++c)
            {
                auto difference = std::abs((int) bytes[c]
                                           - (int) (std::uint8_t) expected.bytes[c]);
                pixelDiffers = pixelDiffers || difference != 0;
                result.worstDifference =
                    std::max(result.worstDifference, difference);
            }

            differing += pixelDiffers ? 1 : 0;
        }

        ++result.images;
        result.exactImages += differing == 0 ? 1 : 0;
        result.pixels += bytes.size() / channels;
        result.differingPixels += differing;
    }

    return result;
}

// The coverage ColorCanvas draws for an alpha scene of opaque fills: the alpha of
// the scene replayed in colour.
inline std::optional<Mask> colorCoverage(const Scene& alphaScene,
                                         const Records& records)
{
    auto asColor = alphaScene;
    asColor.format = "rgba";
    auto bitmap = replayColor(asColor, records);

    if (!bitmap)
        return std::nullopt;

    auto mask = Mask {bitmap->width, bitmap->height};

    for (auto i = 0; i < mask.pixels.size(); ++i)
        mask.pixels[i] = bitmap->pixels[i].a;

    return mask;
}

// For a colour scene "<colourRoot><rest>", whose fills are drawn one each by the
// alpha scenes "<coverageRoot><rest>/<k>": 1 at the pixels where ColorCanvas's
// coverage matches every one of them, so where the colour scene's coverage is
// exact.
inline std::optional<Vector<std::uint8_t>>
    exactCoveragePixels(const Scene& scene,
                        const std::map<std::string, const Scene*>& byName,
                        const Records& records,
                        const std::string& colourRoot,
                        const std::string& coverageRoot)
{
    auto exact = Vector<std::uint8_t> {};
    exact.resize(scene.width * scene.height, 1);
    auto base = coverageRoot + scene.name.substr(colourRoot.size()) + "/";

    for (auto k = 0;; ++k)
    {
        auto found = byName.find(base + std::to_string(k));

        if (found == byName.end())
            return k == 0 ? std::nullopt : std::optional {exact};

        auto record = records.find(found->first);
        auto mask = colorCoverage(*found->second, records);

        if (record == records.end() || !mask
            || record->second.bytes.size() != exact.size())
            return std::nullopt;

        for (auto i = 0; i < exact.size(); ++i)
            if (mask->pixels[i] != (std::uint8_t) record->second.bytes[i])
                exact[i] = 0;
    }
}

// Clears the pixels of a scene, 1 each to compare, that a comparison leaves out.
using PixelFilter = std::function<void(const Scene&, Vector<std::uint8_t>&)>;

// compareGroup over the pixels of each colour scene whose coverage is exact.
inline GroupResult compareExactCoverage(
    const Vector<Scene>& scenes,
    const Records& records,
    const std::string& group,
    const std::string& colourRoot,
    const std::string& coverageRoot,
    const PixelFilter& leaveOut = [](const Scene&, Vector<std::uint8_t>&) {})
{
    auto byName = std::map<std::string, const Scene*> {};

    for (const auto& scene: scenes)
        byName[scene.name] = &scene;

    auto result = GroupResult {};

    for (const auto& scene: scenes)
    {
        if (!isInGroup(scene.name, group))
            continue;

        auto found = records.find(scene.name);
        auto exact =
            exactCoveragePixels(scene, byName, records, colourRoot, coverageRoot);

        if (found == records.end() || found->second.channels != 4 || !exact)
        {
            ++result.missing;
            continue;
        }

        leaveOut(scene, *exact);
        auto bitmap = replayColor(scene, records);

        if (!bitmap)
        {
            ++result.unsupported;
            continue;
        }

        auto bytes = bytesOf(*bitmap);
        const auto& expected = found->second.bytes;
        auto differing = 0;

        for (auto pixel = 0; pixel < exact->size(); ++pixel)
        {
            if (!(*exact)[pixel])
                continue;

            auto pixelDiffers = false;

            for (auto c = pixel * 4; c < pixel * 4 + 4; ++c)
            {
                auto difference =
                    std::abs((int) bytes[c] - (int) (std::uint8_t) expected[c]);
                pixelDiffers = pixelDiffers || difference != 0;
                result.worstDifference =
                    std::max(result.worstDifference, difference);
            }

            differing += pixelDiffers ? 1 : 0;
            ++result.pixels;
        }

        ++result.images;
        result.exactImages += differing == 0 ? 1 : 0;
        result.differingPixels += differing;
    }

    return result;
}

struct OutlineComparison
{
    bool sameElements = false;
    double largestDistance = 0.0;
};

inline double distanceToSegment(Point p, Point a, Point b)
{
    auto dx = b.x - a.x;
    auto dy = b.y - a.y;
    auto lengthSquared = dx * dx + dy * dy;
    auto t = lengthSquared == 0.0
                 ? 0.0
                 : std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / lengthSquared,
                              0.0,
                              1.0);
    return std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy);
}

// The largest distance from a point of one outline, flattened finely, to the
// other, both ways.
inline double outlineDistance(const Path& a, const Path& b)
{
    constexpr auto fine = 1.0 / 4096.0;
    auto pa = flatten(a, fine);
    auto pb = flatten(b, fine);

    auto oneWay = [](const Vector<Polygon>& from, const Vector<Polygon>& to)
    {
        auto worst = 0.0;

        for (const auto& polygon: from)
            for (const auto& point: polygon)
            {
                auto nearest = std::numeric_limits<double>::max();

                for (const auto& other: to)
                    for (auto i = 0; i < other.size(); ++i)
                        nearest = std::min(
                            nearest,
                            distanceToSegment(
                                point, other[i], other[(i + 1) % other.size()]));

                worst = std::max(worst, nearest);
            }

        return worst;
    };

    if (pa.empty() || pb.empty())
        return pa.empty() && pb.empty() ? 0.0 : std::numeric_limits<double>::max();

    return std::max(oneWay(pa, pb), oneWay(pb, pa));
}

// The same verbs in the same order with every point within 1e-9, else the
// largest distance between the two flattened outlines.
inline OutlineComparison compareOutlines(const Path& ours, const Path& recorded)
{
    const auto& a = ours.getElements();
    const auto& b = recorded.getElements();
    auto comparison = OutlineComparison {};
    auto sameVerbs = a.size() == b.size();

    for (auto i = 0; sameVerbs && i < a.size(); ++i)
        sameVerbs = a[i].verb == b[i].verb;

    if (sameVerbs)
    {
        auto worst = 0.0;

        for (auto i = 0; i < a.size(); ++i)
            for (auto k = 0; k < 3; ++k)
                worst = std::max(worst,
                                 std::hypot(a[i].points[k].x - b[i].points[k].x,
                                            a[i].points[k].y - b[i].points[k].y));

        if (worst <= 1e-9)
        {
            comparison.sameElements = true;
            comparison.largestDistance = worst;
            return comparison;
        }
    }

    comparison.largestDistance = outlineDistance(ours, recorded);
    return comparison;
}

// Each outline record a scene's strokeinfo, strokedinfo and dashinfo commands
// made, with eacp-canvas's own outline of the same path: visit(name, ours).
template <typename Visit>
void forEachOutline(const Scene& scene, Visit&& visit)
{
    auto path = Path {};
    auto state = StrokeState {};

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
        else if (command == "width")
            state.style.width = number(1);
        else if (command == "cap")
            state.style.cap = lineCapNamed((int) number(1)).value_or(LineCap::butt);
        else if (command == "join")
            state.style.join =
                lineJoinNamed((int) number(1)).value_or(LineJoin::miter);
        else if (command == "miter")
            state.style.miterLimit = number(1);
        else if (command == "dash")
        {
            state.style.dashPhase = number(1);
            state.style.dashes.clear();

            for (auto i = 0; i < (int) number(2); ++i)
                state.style.dashes.add(number(3 + i));
        }
        else if (command == "strokeinfo")
        {
            auto style = StrokeStyle {};
            style.width = number(2);
            style.cap = lineCapNamed((int) number(3)).value_or(LineCap::butt);
            style.join = lineJoinNamed((int) number(4)).value_or(LineJoin::miter);
            style.miterLimit = number(5);
            visit(words[1], strokeOutline(path, style));
            path.clear();
        }
        else if (command == "strokedinfo")
        {
            visit(words[1], strokeOutline(path, state.style));
            path.clear();
        }
        else if (command == "dashinfo")
        {
            auto dashes = Vector<double> {};

            for (auto i = 0; i < (int) number(3); ++i)
                dashes.add(number(4 + i));

            visit(words[1], dashPath(path, dashes, number(2)));
            path.clear();
        }
        else if (command == "fill" || command == "eofill" || command == "stroke"
                 || command == "strokedfill" || command == "clip"
                 || command == "eoclip" || command.ends_with("info"))
            path.clear();
    }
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

inline void checkResult(const GroupResult& result, const Expectation& expectation)
{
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

inline void checkExpectation(const Vector<Scene>& scenes,
                             const Records& records,
                             const Expectation& expectation)
{
    checkResult(compareGroup(scenes, records, expectation.group), expectation);
}
} // namespace CanvasTesting
