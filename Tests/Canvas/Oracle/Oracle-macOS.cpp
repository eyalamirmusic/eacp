// Draws the scenes of a scene file with CoreGraphics and CoreText and records
// the pixels and text layout. See ../README.md for both formats.
//
//   CanvasOracle scenes.txt fontDirectory output.bin

#include <ApplicationServices/ApplicationServices.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace
{
template <typename T>
struct Ref
{
    Ref(T valueToUse = nullptr)
        : value(valueToUse)
    {
    }

    Ref(const Ref& other)
        : value(other.value)
    {
        if (value != nullptr)
            CFRetain(value);
    }

    Ref& operator=(Ref other)
    {
        std::swap(value, other.value);
        return *this;
    }

    ~Ref()
    {
        if (value != nullptr)
            CFRelease(value);
    }

    operator T() const { return value; }

    T value = nullptr;
};

struct Record
{
    std::string name;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t channels = 0;
    std::vector<std::uint8_t> bytes;
};

class Output
{
public:
    explicit Output(const std::string& path)
        : file(path, std::ios::binary)
    {
        file.write("ECGO0001", 8);
    }

    void write(const Record& record)
    {
        word((std::uint32_t) record.name.size());
        file.write(record.name.data(), (std::streamsize) record.name.size());
        word(record.width);
        word(record.height);
        word(record.channels);
        word((std::uint32_t) record.bytes.size());
        file.write((const char*) record.bytes.data(),
                   (std::streamsize) record.bytes.size());
    }

    void text(const std::string& name, const std::string& contents)
    {
        write({name, 0, 0, 0, {contents.begin(), contents.end()}});
    }

private:
    void word(std::uint32_t value) { file.write((const char*) &value, 4); }

    std::ofstream file;
};

std::string toString(CFStringRef string)
{
    if (string == nullptr)
        return {};

    char buffer[512] = {};
    CFStringGetCString(string, buffer, sizeof(buffer), kCFStringEncodingUTF8);
    return buffer;
}

Ref<CFStringRef> toCFString(const std::string& text)
{
    return CFStringCreateWithBytes(nullptr,
                                   (const UInt8*) text.data(),
                                   (CFIndex) text.size(),
                                   kCFStringEncodingUTF8,
                                   false);
}

std::string number(double value)
{
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

void printPathElement(void* info, const CGPathElement* element)
{
    static constexpr const char* names[] = {"m", "l", "q", "c", "z"};
    static constexpr int counts[] = {1, 1, 2, 3, 0};
    auto& out = *static_cast<std::ostringstream*>(info);

    out << names[element->type];

    for (auto i = 0; i < counts[element->type]; ++i)
        out << ' ' << number(element->points[i].x) << ' '
            << number(element->points[i].y);

    out << '\n';
}

std::string pathText(CGPathRef path)
{
    auto out = std::ostringstream {};

    if (path != nullptr)
        CGPathApply(path, &out, printPathElement);

    return out.str();
}

// The bytes ../Common.h's noiseImage gives the same seed.
std::vector<std::uint8_t>
    noiseBytes(int width, int height, std::uint32_t seed, bool opaque)
{
    auto bytes = std::vector<std::uint8_t>((std::size_t) width * height * 4);

    for (auto i = std::size_t {0}; i < bytes.size(); ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        bytes[i] =
            opaque && i % 4 == 3 ? std::uint8_t {255} : (std::uint8_t) (seed >> 24);
    }

    return bytes;
}

// The bytes ../Common.h's rampImage gives the same size.
std::vector<std::uint8_t> rampBytes(int width, int height)
{
    auto bytes = std::vector<std::uint8_t> {};

    for (auto y = 0; y < height; ++y)
        for (auto x = 0; x < width; ++x)
            for (auto value: {x * 255 / std::max(width - 1, 1),
                              y * 255 / std::max(height - 1, 1),
                              (x * 7 + y * 13) & 255,
                              255 - ((x * y) & 127)})
                bytes.push_back((std::uint8_t) value);

    return bytes;
}

std::vector<std::uint8_t> hexBytes(int pixelCount, std::istream& words)
{
    auto bytes = std::vector<std::uint8_t> {};

    for (auto i = 0; i < pixelCount; ++i)
    {
        auto word = std::string {};
        words >> word;
        auto rgba = std::strtoul(word.c_str(), nullptr, 16);

        for (auto shift: {24, 16, 8, 0})
            bytes.push_back((std::uint8_t) (rgba >> shift));
    }

    return bytes;
}

class Interpreter
{
public:
    Interpreter(std::string fontDirectoryToUse, Output& outputToUse)
        : fontDirectory(std::move(fontDirectoryToUse))
        , output(outputToUse)
        , sRGB(CGColorSpaceCreateWithName(kCGColorSpaceSRGB))
    {
    }

    void run(std::istream& scenes)
    {
        auto line = std::string {};
        auto lineNumber = 0;

        while (std::getline(scenes, line))
        {
            ++lineNumber;

            if (line.empty() || line[0] == '#')
                continue;

            auto words = std::istringstream {line};
            auto command = std::string {};
            words >> command;

            if (!execute(command, words))
            {
                std::cerr << "line " << lineNumber << ": " << line << '\n';
                std::exit(1);
            }
        }

        finishScene();
    }

private:
    static double next(std::istream& words)
    {
        auto token = std::string {};
        words >> token;
        return std::strtod(token.c_str(), nullptr);
    }

    static CGPoint point(std::istream& words)
    {
        auto x = next(words);
        return {x, next(words)};
    }

    static CGRect rect(std::istream& words)
    {
        auto origin = point(words);
        auto w = next(words);
        return {origin, {w, next(words)}};
    }

    Ref<CGColorRef> color(std::istream& words) const
    {
        CGFloat components[4];

        for (auto& component: components)
            component = next(words);

        return CGColorCreate(sRGB, components);
    }

    Ref<CGGradientRef> gradient(std::istream& words) const
    {
        auto count = (int) next(words);
        auto components = std::vector<CGFloat> {};
        auto locations = std::vector<CGFloat> {};

        for (auto i = 0; i < count; ++i)
        {
            locations.push_back(next(words));

            for (auto c = 0; c < 4; ++c)
                components.push_back(next(words));
        }

        return CGGradientCreateWithColorComponents(
            sRGB, components.data(), locations.data(), (size_t) count);
    }

    void beginScene(std::istream& words)
    {
        finishScene();

        auto format = std::string {};
        words >> scene.name >> scene.width >> scene.height >> format;
        scene.channels = format == "alpha" ? 1 : 4;
        scene.bytes.assign((std::size_t) scene.width * scene.height * scene.channels,
                           0);

        auto alphaOnly = scene.channels == 1;
        auto info = alphaOnly ? (CGBitmapInfo) kCGImageAlphaOnly
                              : (CGBitmapInfo) kCGImageAlphaPremultipliedLast;

        if (format == "opaque")
            info = (CGBitmapInfo) kCGImageAlphaNoneSkipLast;

        context = CGBitmapContextCreate(scene.bytes.data(),
                                        scene.width,
                                        scene.height,
                                        8,
                                        (size_t) scene.width * scene.channels,
                                        alphaOnly ? nullptr : (CGColorSpaceRef) sRGB,
                                        info);
        path = CGPathCreateMutable();
    }

    void finishScene()
    {
        if (context == nullptr)
            return;

        CGContextFlush(context);
        output.write(scene);
        CGContextRelease(context);
        context = nullptr;
    }

    void usePath(const std::function<void()>& draw)
    {
        CGContextBeginPath(context);
        CGContextAddPath(context, path);
        draw();
        path = CGPathCreateMutable();
    }

    void setFont(std::istream& words)
    {
        auto file = std::string {};
        words >> file;
        auto size = next(words);

        auto full = fontDirectory + "/" + file;
        Ref<CFURLRef> url(CFURLCreateFromFileSystemRepresentation(
            nullptr, (const UInt8*) full.data(), (CFIndex) full.size(), false));
        Ref<CGDataProviderRef> provider(CGDataProviderCreateWithURL(url));
        Ref<CGFontRef> graphicsFont(CGFontCreateWithDataProvider(provider));

        if (graphicsFont == nullptr)
        {
            std::cerr << "no font " << full << '\n';
            std::exit(1);
        }

        font = CTFontCreateWithGraphicsFont(graphicsFont, size, nullptr, nullptr);
    }

    void setNamedFont(std::istream& words)
    {
        auto name = std::string {};
        words >> name;
        auto size = next(words);
        font = CTFontCreateWithName(toCFString(name), size, nullptr);
    }

    double glyphTop(const char* glyphName) const
    {
        Ref<CGFontRef> graphicsFont(CTFontCopyGraphicsFont(font, nullptr));
        Ref<CFStringRef> name(
            CFStringCreateWithCString(nullptr, glyphName, kCFStringEncodingUTF8));
        auto glyph = CGFontGetGlyphWithGlyphName(graphicsFont, name);

        if (glyph == 0)
            return 0.0;

        auto bounds = CGRect {};
        CTFontGetBoundingRectsForGlyphs(
            font, kCTFontOrientationHorizontal, &glyph, &bounds, 1);
        return CGRectGetMaxY(bounds);
    }

    void describeZones(std::istream& words)
    {
        auto name = std::string {};
        words >> name;

        auto out = std::ostringstream {};
        out << "xHeightTop " << number(glyphTop("o")) << "\ncapTop "
            << number(glyphTop("X")) << "\nfontTop "
            << number(CGRectGetMaxY(CTFontGetBoundingBox(font))) << "\n";
        output.text(name, out.str());
    }

    static std::string restOf(std::istream& words)
    {
        auto text = std::string {};
        std::getline(words >> std::ws, text);
        return text;
    }

    void describeFont(std::istream& words)
    {
        auto name = std::string {};
        words >> name;

        auto out = std::ostringstream {};
        out << "ascent " << number(CTFontGetAscent(font)) << "\ndescent "
            << number(CTFontGetDescent(font)) << "\nleading "
            << number(CTFontGetLeading(font)) << "\nunitsPerEm "
            << CTFontGetUnitsPerEm(font) << "\nunderlinePosition "
            << number(CTFontGetUnderlinePosition(font)) << "\nunderlineThickness "
            << number(CTFontGetUnderlineThickness(font)) << "\nxHeight "
            << number(CTFontGetXHeight(font)) << "\ncapHeight "
            << number(CTFontGetCapHeight(font)) << "\n";
        output.text(name, out.str());
    }

    void describeGlyph(std::istream& words)
    {
        auto name = std::string {};
        words >> name;
        auto glyph = (CGGlyph) next(words);
        Ref<CGPathRef> outline(CTFontCreatePathForGlyph(font, glyph, nullptr));
        output.text(name, pathText(outline));
    }

    Ref<CTLineRef> lineOf(const std::string& text) const
    {
        const void* keys[] = {kCTFontAttributeName,
                              kCTForegroundColorFromContextAttributeName};
        const void* values[] = {font.value, kCFBooleanTrue};
        Ref<CFDictionaryRef> attributes(
            CFDictionaryCreate(nullptr,
                               keys,
                               values,
                               2,
                               &kCFTypeDictionaryKeyCallBacks,
                               &kCFTypeDictionaryValueCallBacks));
        auto string = toCFString(text);
        Ref<CFAttributedStringRef> attributed(
            CFAttributedStringCreate(nullptr, string, attributes));

        return CTLineCreateWithAttributedString(attributed);
    }

    void describeLine(std::istream& words)
    {
        auto name = std::string {};
        words >> name;
        auto line = lineOf(restOf(words));
        auto out = std::ostringstream {};
        CGFloat ascent = 0, descent = 0, leading = 0;
        auto width = CTLineGetTypographicBounds(line, &ascent, &descent, &leading);

        out << "width " << number(width) << "\n";

        auto* runs = CTLineGetGlyphRuns(line);

        for (auto r = CFIndex {0}; r < CFArrayGetCount(runs); ++r)
        {
            auto run = (CTRunRef) CFArrayGetValueAtIndex(runs, r);
            auto count = CTRunGetGlyphCount(run);
            auto all = CFRangeMake(0, 0);
            auto glyphs = std::vector<CGGlyph>((std::size_t) count);
            auto positions = std::vector<CGPoint>((std::size_t) count);
            auto advances = std::vector<CGSize>((std::size_t) count);
            auto indices = std::vector<CFIndex>((std::size_t) count);
            CTRunGetGlyphs(run, all, glyphs.data());
            CTRunGetPositions(run, all, positions.data());
            CTRunGetAdvances(run, all, advances.data());
            CTRunGetStringIndices(run, all, indices.data());

            auto runFont = (CTFontRef) CFDictionaryGetValue(CTRunGetAttributes(run),
                                                            kCTFontAttributeName);
            Ref<CFStringRef> runFontName(CTFontCopyPostScriptName(runFont));
            out << "run " << toString(runFontName) << " " << CTRunGetStatus(run)
                << "\n";

            for (auto i = std::size_t {0}; i < glyphs.size(); ++i)
                out << glyphs[i] << ' ' << number(positions[i].x) << ' '
                    << number(positions[i].y) << ' ' << number(advances[i].width)
                    << ' ' << indices[i] << '\n';
        }

        output.text(name, out.str());
    }

    void describeBreaks(std::istream& words)
    {
        auto name = std::string {};
        words >> name;
        auto width = next(words);
        auto string = toCFString(restOf(words));
        const void* keys[] = {kCTFontAttributeName};
        const void* values[] = {font.value};
        Ref<CFDictionaryRef> attributes(
            CFDictionaryCreate(nullptr,
                               keys,
                               values,
                               1,
                               &kCFTypeDictionaryKeyCallBacks,
                               &kCFTypeDictionaryValueCallBacks));
        Ref<CFAttributedStringRef> attributed(
            CFAttributedStringCreate(nullptr, string, attributes));
        Ref<CTTypesetterRef> typesetter(
            CTTypesetterCreateWithAttributedString(attributed));
        auto out = std::ostringstream {};
        auto length = CFStringGetLength(string);

        for (auto start = CFIndex {0}; start < length;)
        {
            auto count = CTTypesetterSuggestLineBreak(typesetter, start, width);

            if (count <= 0)
                break;

            start += count;
            out << start << '\n';
        }

        output.text(name, out.str());
    }

    void drawGlyph(std::istream& words)
    {
        auto glyph = (CGGlyph) next(words);
        auto position = point(words);
        CTFontDrawGlyphs(font, &glyph, &position, 1, context);
    }

    void setImage(const std::string& kind, std::istream& words)
    {
        auto width = (int) next(words);
        auto height = (int) next(words);
        auto bytes = std::vector<std::uint8_t> {};

        if (kind == "noise")
        {
            auto seed = (std::uint32_t) next(words);
            bytes = noiseBytes(width, height, seed, next(words) != 0);
        }
        else
            bytes = kind == "ramp" ? rampBytes(width, height)
                                   : hexBytes(width * height, words);

        Ref<CFDataRef> data(
            CFDataCreate(nullptr, bytes.data(), (CFIndex) bytes.size()));
        Ref<CGDataProviderRef> provider(CGDataProviderCreateWithCFData(data));
        image = CGImageCreate((size_t) width,
                              (size_t) height,
                              8,
                              32,
                              (size_t) width * 4,
                              sRGB,
                              (CGBitmapInfo) kCGImageAlphaLast,
                              provider,
                              nullptr,
                              false,
                              kCGRenderingIntentDefault);
    }

    void setDash(std::istream& words)
    {
        auto phase = next(words);
        auto count = (int) next(words);
        auto lengths = std::vector<CGFloat> {};

        for (auto i = 0; i < count; ++i)
            lengths.push_back(next(words));

        CGContextSetLineDash(context, phase, lengths.data(), lengths.size());
    }

    bool executePath(const std::string& command, std::istream& words)
    {
        if (command == "m")
        {
            auto p = point(words);
            CGPathMoveToPoint(path, nullptr, p.x, p.y);
        }
        else if (command == "l")
        {
            auto p = point(words);
            CGPathAddLineToPoint(path, nullptr, p.x, p.y);
        }
        else if (command == "q")
        {
            auto a = point(words);
            auto p = point(words);
            CGPathAddQuadCurveToPoint(path, nullptr, a.x, a.y, p.x, p.y);
        }
        else if (command == "c")
        {
            auto a = point(words);
            auto b = point(words);
            auto p = point(words);
            CGPathAddCurveToPoint(path, nullptr, a.x, a.y, b.x, b.y, p.x, p.y);
        }
        else if (command == "z")
            CGPathCloseSubpath(path);
        else if (command == "rect")
            CGPathAddRect(path, nullptr, rect(words));
        else if (command == "ellipse")
            CGPathAddEllipseInRect(path, nullptr, rect(words));
        else if (command == "rrect")
        {
            auto r = rect(words);
            auto cornerWidth = next(words);
            CGPathAddRoundedRect(path, nullptr, r, cornerWidth, next(words));
        }
        else if (command == "arc")
        {
            auto centre = point(words);
            auto radius = next(words);
            auto from = next(words);
            auto to = next(words);
            CGPathAddArc(path,
                         nullptr,
                         centre.x,
                         centre.y,
                         radius,
                         from,
                         to,
                         next(words) != 0);
        }
        else if (command == "arcto")
        {
            auto a = point(words);
            auto b = point(words);
            CGPathAddArcToPoint(path, nullptr, a.x, a.y, b.x, b.y, next(words));
        }
        else if (command == "fill")
            usePath([&] { CGContextFillPath(context); });
        else if (command == "eofill")
            usePath([&] { CGContextEOFillPath(context); });
        else if (command == "stroke")
            usePath([&] { CGContextStrokePath(context); });
        else if (command == "fillstroke")
            usePath([&] { CGContextDrawPath(context, kCGPathFillStroke); });
        else if (command == "strokedfill")
            usePath(
                [&]
                {
                    CGContextReplacePathWithStrokedPath(context);
                    CGContextFillPath(context);
                });
        else if (command == "clip")
            usePath([&] { CGContextClip(context); });
        else if (command == "eoclip")
            usePath([&] { CGContextEOClip(context); });
        else if (command == "pathinfo")
        {
            auto name = std::string {};
            words >> name;
            output.text(name, pathText(path));
            path = CGPathCreateMutable();
        }
        else if (command == "strokeinfo")
        {
            auto name = std::string {};
            words >> name;
            auto width = next(words);
            auto cap = (CGLineCap) next(words);
            auto join = (CGLineJoin) next(words);
            Ref<CGPathRef> stroked(CGPathCreateCopyByStrokingPath(
                path, nullptr, width, cap, join, next(words)));
            output.text(name, pathText(stroked));
            path = CGPathCreateMutable();
        }
        else if (command == "strokedinfo")
        {
            auto name = std::string {};
            words >> name;
            usePath(
                [&]
                {
                    CGContextReplacePathWithStrokedPath(context);
                    Ref<CGPathRef> stroked(CGContextCopyPath(context));
                    output.text(name, pathText(stroked));
                    CGContextBeginPath(context);
                });
        }
        else if (command == "dashinfo")
        {
            auto name = std::string {};
            words >> name;
            auto phase = next(words);
            auto count = (int) next(words);
            auto lengths = std::vector<CGFloat> {};

            for (auto i = 0; i < count; ++i)
                lengths.push_back(next(words));

            Ref<CGPathRef> dashed(CGPathCreateCopyByDashingPath(
                path, nullptr, phase, lengths.data(), lengths.size()));
            output.text(name, pathText(dashed));
            path = CGPathCreateMutable();
        }
        else
            return false;

        return true;
    }

    bool executeState(const std::string& command, std::istream& words)
    {
        if (command == "save")
            CGContextSaveGState(context);
        else if (command == "restore")
            CGContextRestoreGState(context);
        else if (command == "ctm")
        {
            auto m = CGAffineTransform {};

            for (auto* field: {&m.a, &m.b, &m.c, &m.d, &m.tx, &m.ty})
                *field = next(words);

            CGContextConcatCTM(context, m);
        }
        else if (command == "aa")
            CGContextSetShouldAntialias(context, next(words) != 0);
        else if (command == "smooth")
        {
            auto enabled = next(words) != 0;
            CGContextSetAllowsFontSmoothing(context, enabled);
            CGContextSetShouldSmoothFonts(context, enabled);
        }
        else if (command == "subpixel")
        {
            auto enabled = next(words) != 0;
            CGContextSetAllowsFontSubpixelPositioning(context, enabled);
            CGContextSetShouldSubpixelPositionFonts(context, enabled);
            CGContextSetAllowsFontSubpixelQuantization(context, enabled);
            CGContextSetShouldSubpixelQuantizeFonts(context, enabled);
        }
        else if (command == "flatness")
            CGContextSetFlatness(context, next(words));
        else if (command == "width")
            CGContextSetLineWidth(context, next(words));
        else if (command == "cap")
            CGContextSetLineCap(context, (CGLineCap) next(words));
        else if (command == "join")
            CGContextSetLineJoin(context, (CGLineJoin) next(words));
        else if (command == "miter")
            CGContextSetMiterLimit(context, next(words));
        else if (command == "dash")
            setDash(words);
        else if (command == "fillcolor")
            CGContextSetFillColorWithColor(context, color(words));
        else if (command == "strokecolor")
            CGContextSetStrokeColorWithColor(context, color(words));
        else if (command == "alpha")
            CGContextSetAlpha(context, next(words));
        else if (command == "blend")
            CGContextSetBlendMode(context, (CGBlendMode) next(words));
        else if (command == "shadow")
        {
            auto offset = point(words);
            auto blur = next(words);
            CGContextSetShadowWithColor(
                context, {offset.x, offset.y}, blur, color(words));
        }
        else if (command == "interpolation")
            CGContextSetInterpolationQuality(context,
                                             (CGInterpolationQuality) next(words));
        else if (command == "layer")
            CGContextBeginTransparencyLayer(context, nullptr);
        else if (command == "layerrect")
            CGContextBeginTransparencyLayerWithRect(context, rect(words), nullptr);
        else if (command == "endlayer")
            CGContextEndTransparencyLayer(context);
        else
            return false;

        return true;
    }

    bool executePaint(const std::string& command, std::istream& words)
    {
        if (command == "fillrect")
            CGContextFillRect(context, rect(words));
        else if (command == "clearrect")
            CGContextClearRect(context, rect(words));
        else if (command == "pixels" || command == "noise" || command == "ramp")
            setImage(command, words);
        else if (command == "image")
            CGContextDrawImage(context, rect(words), image);
        else if (command == "linear")
        {
            auto from = point(words);
            auto to = point(words);
            auto options = (CGGradientDrawingOptions) next(words);
            CGContextDrawLinearGradient(context, gradient(words), from, to, options);
        }
        else if (command == "radial")
        {
            auto from = point(words);
            auto fromRadius = next(words);
            auto to = point(words);
            auto toRadius = next(words);
            auto options = (CGGradientDrawingOptions) next(words);
            CGContextDrawRadialGradient(
                context, gradient(words), from, fromRadius, to, toRadius, options);
        }
        else if (command == "font")
            setFont(words);
        else if (command == "fontnamed")
            setNamedFont(words);
        else if (command == "fontinfo")
            describeFont(words);
        else if (command == "zoneinfo")
            describeZones(words);
        else if (command == "glyph")
            drawGlyph(words);
        else if (command == "glyphinfo")
            describeGlyph(words);
        else if (command == "text")
        {
            auto position = point(words);
            CGContextSetTextPosition(context, position.x, position.y);
            CTLineDraw(lineOf(restOf(words)), context);
        }
        else if (command == "lineinfo")
            describeLine(words);
        else if (command == "breakinfo")
            describeBreaks(words);
        else
            return false;

        return true;
    }

    bool execute(const std::string& command, std::istream& words)
    {
        if (command == "scene")
        {
            beginScene(words);
            return true;
        }

        return executePath(command, words) || executeState(command, words)
               || executePaint(command, words);
    }

    std::string fontDirectory;
    Output& output;

    Ref<CGColorSpaceRef> sRGB;
    Ref<CTFontRef> font;
    Ref<CGMutablePathRef> path;
    Ref<CGImageRef> image;

    Record scene;
    CGContextRef context = nullptr;
};
} // namespace

int main(int argc, char** argv)
{
    if (argc != 4)
    {
        std::cerr << "usage: CanvasOracle scenes.txt fontDirectory output.bin\n";
        return 2;
    }

    auto scenes = std::ifstream {argv[1]};
    auto output = Output {argv[3]};
    Interpreter {argv[2], output}.run(scenes);

    return 0;
}
