#include "Common.h"

#include <array>

using namespace CanvasTesting;

namespace CanvasBlendTests
{
using nano::check;

constexpr auto firstSeparable = 1;
constexpr auto lastSeparable = 11;
constexpr auto firstHsl = 12;
constexpr auto lastHsl = 15;
constexpr auto firstPorterDuff = 18;
constexpr auto lastPorterDuff = 27;
constexpr auto fullCoverage = 255;
constexpr auto partCoverage = 101;

// The translucent source at full and part coverage, then the opaque one at part
// coverage.
struct Painted
{
    Rgba8 full;
    Rgba8 part;
    Rgba8 opaquePart;
};

struct RecordedMode
{
    int mode;
    Painted premultiplied;
    Painted alphaIgnored;
};

constexpr auto backdrop = Rgba8 {107, 54, 161, 179};
constexpr auto translucentInk = Rgba8 {26, 102, 51, 128};
constexpr auto opaqueInk = Rgba8 {230, 89, 26, 255};

constexpr RecordedMode recordedModes[] = {
    {1,
     {{72, 79, 128, 217}, {93, 64, 147, 194}, {130, 50, 107, 209}},
     {{64, 48, 112, 255}, {90, 52, 141, 255}, {103, 40, 104, 255}}},
    {2,
     {{122, 134, 180, 217}, {113, 86, 168, 194}, {160, 82, 165, 209}},
     {{122, 134, 180, 255}, {113, 86, 168, 255}, {160, 82, 165, 255}}},
    {3,
     {{93, 100, 174, 217}, {101, 72, 166, 194}, {157, 58, 158, 209}},
     {{75, 70, 151, 255}, {94, 60, 157, 255}, {141, 47, 131, 255}}},
    {4,
     {{79, 84, 131, 217}, {96, 66, 149, 194}, {134, 64, 107, 209}},
     {{79, 54, 131, 255}, {96, 54, 149, 255}, {107, 54, 107, 255}}},
    {5,
     {{115, 129, 176, 217}, {110, 83, 167, 194}, {156, 68, 164, 209}},
     {{107, 129, 161, 255}, {107, 83, 161, 255}, {156, 68, 161, 255}}},
    {6,
     {{128, 191, 217, 217}, {115, 105, 188, 194}, {209, 76, 171, 209}},
     {{121, 160, 215, 255}, {112, 93, 182, 255}, {255, 65, 168, 255}}},
    {7,
     {{0, 68, 163, 217}, {51, 59, 161, 194}, {131, 0, 99, 209}},
     {{0, 28, 90, 255}, {0, 43, 132, 255}, {101, 0, 0, 255}}},
    {8,
     {{102, 96, 175, 217}, {105, 70, 166, 194}, {148, 60, 159, 209}},
     {{88, 67, 155, 255}, {99, 59, 158, 255}, {127, 49, 142, 255}}},
    {9,
     {{83, 122, 160, 217}, {97, 80, 160, 194}, {157, 58, 113, 209}},
     {{75, 114, 145, 255}, {94, 77, 154, 255}, {154, 47, 110, 255}}},
    {10,
     {{96, 102, 140, 217}, {103, 72, 153, 194}, {113, 46, 157, 209}},
     {{81, 102, 110, 255}, {97, 72, 141, 255}, {113, 46, 151, 255}}},
    {11,
     {{111, 113, 148, 217}, {109, 77, 156, 194}, {122, 74, 158, 209}},
     {{111, 113, 148, 255}, {109, 77, 156, 255}, {122, 74, 158, 255}}},
    {12,
     {{68, 118, 120, 217}, {92, 79, 145, 194}, {146, 68, 111, 209}},
     {{60, 88, 105, 255}, {89, 67, 139, 255}, {119, 57, 108, 255}}},
    {13,
     {{115, 84, 176, 217}, {110, 66, 167, 194}, {136, 61, 171, 209}},
     {{112, 48, 177, 255}, {109, 52, 168, 255}, {116, 44, 189, 255}}},
    {14,
     {{68, 118, 120, 217}, {92, 79, 145, 194}, {153, 65, 104, 209}},
     {{53, 92, 101, 255}, {86, 70, 138, 255}, {131, 54, 97, 255}}},
    {15,
     {{125, 96, 185, 217}, {114, 70, 171, 194}, {137, 67, 167, 209}},
     {{140, 87, 194, 255}, {119, 66, 173, 255}, {124, 71, 178, 255}}},
    {18,
     {{18, 72, 36, 90}, {72, 61, 111, 144}, {129, 58, 104, 179}},
     {{26, 102, 51, 128}, {74, 73, 117, 158}, {155, 67, 107, 209}}},
    {19,
     {{8, 30, 15, 38}, {68, 45, 103, 123}, {92, 43, 100, 138}},
     {{0, 0, 0, 0}, {65, 33, 97, 108}, {65, 33, 97, 108}}},
    {20,
     {{72, 98, 116, 179}, {93, 71, 143, 179}, {129, 58, 104, 179}},
     {{79, 129, 131, 217}, {96, 83, 149, 194}, {155, 67, 107, 209}}},
    {21,
     {{115, 84, 176, 217}, {110, 66, 167, 194}, {134, 64, 164, 209}},
     {backdrop, backdrop, backdrop}},
    {22,
     {{54, 27, 81, 90}, {86, 43, 129, 144}, backdrop},
     {{54, 27, 81, 90}, {86, 43, 129, 144}, backdrop}},
    {23,
     {{53, 27, 80, 89}, {86, 43, 129, 143}, {65, 33, 97, 108}},
     {{53, 27, 80, 89}, {86, 43, 129, 143}, {65, 33, 97, 108}}},
    {24,
     {{61, 58, 96, 128}, {89, 55, 135, 159}, {134, 64, 164, 209}},
     {{54, 27, 81, 90}, {86, 43, 129, 144}, backdrop}},
    {25,
     {{61, 57, 95, 127}, {89, 55, 135, 158}, {92, 43, 100, 138}},
     {{53, 27, 80, 89}, {86, 43, 129, 143}, {65, 33, 97, 108}}},
    {26,
     {{81, 104, 160, 255}, {117, 94, 181, 230}, {173, 64, 146, 255}},
     {{5, 28, 84, 255}, {66, 43, 130, 255}, {97, 0, 70, 255}}},
    {27,
     {{133, 156, 212, 255}, {117, 94, 181, 230}, {198, 89, 171, 255}},
     {{133, 156, 212, 255}, {117, 94, 181, 230}, {198, 89, 171, 255}}},
};

void checkPainted(BlendMode mode, BitmapAlpha alpha, const Painted& expected)
{
    check(blend(backdrop, translucentInk, fullCoverage, mode, alpha)
          == expected.full);
    check(blend(backdrop, translucentInk, partCoverage, mode, alpha)
          == expected.part);
    check(blend(backdrop, opaqueInk, partCoverage, mode, alpha)
          == expected.opaquePart);
}

auto tRecordedBytes = nano::test("Canvas/Blend/bytesOfEveryMode") = []
{
    for (const auto& recorded: recordedModes)
    {
        auto mode = *blendModeNamed(recorded.mode);
        checkPainted(mode, BitmapAlpha::premultiplied, recorded.premultiplied);
        checkPainted(mode, BitmapAlpha::ignored, recorded.alphaIgnored);
    }
};

// One channel, premultiplied, of an ink at full coverage over a backdrop.
struct RecordedChannel
{
    BlendMode mode;
    int ink;
    int inkAlpha;
    int backdrop;
    int backdropAlpha;
    int expected;
};

constexpr RecordedChannel recordedChannels[] = {
    {BlendMode::overlay, 0, 255, 127, 255, 0},
    {BlendMode::colorDodge, 255, 255, 0, 255, 0},
    {BlendMode::colorDodge, 254, 255, 1, 255, 255},
    {BlendMode::colorDodge, 253, 255, 1, 255, 127},
    {BlendMode::colorDodge, 79, 200, 107, 161, 191},
    {BlendMode::colorDodge, 108, 108, 69, 250, 252},
    {BlendMode::colorBurn, 0, 255, 255, 255, 255},
    {BlendMode::colorBurn, 0, 255, 254, 255, 0},
    {BlendMode::colorBurn, 2, 255, 254, 255, 128},
    {BlendMode::colorBurn, 60, 89, 27, 228, 0},
    {BlendMode::softLight, 255, 255, 30, 40, 253},
    {BlendMode::softLight, 9, 209, 50, 111, 34},
    {BlendMode::hardLight, 128, 255, 0, 255, 0},
    {BlendMode::hardLight, 13, 25, 244, 244, 246},
};

auto tRecordedLimits = nano::test("Canvas/Blend/limitsOfTheSeparableModes") = []
{
    auto grey = [](int value, int alpha)
    {
        auto channel = (std::uint8_t) value;
        return Rgba8 {channel, channel, channel, (std::uint8_t) alpha};
    };

    for (const auto& recorded: recordedChannels)
    {
        auto blended = blend(grey(recorded.backdrop, recorded.backdropAlpha),
                             grey(recorded.ink, recorded.inkAlpha),
                             fullCoverage,
                             recorded.mode);
        check(blended.r == recorded.expected);
        check(blended.g == recorded.expected);
        check(blended.b == recorded.expected);
    }
};

// An ink at full coverage over a backdrop, both premultiplied.
struct RecordedColour
{
    BlendMode mode;
    Rgba8 ink;
    Rgba8 backdrop;
    Rgba8 expected;
};

constexpr RecordedColour recordedColours[] = {
    {BlendMode::hue, {77, 77, 77, 255}, {37, 235, 140, 255}, {165, 165, 165, 255}},
    {BlendMode::hue, {6, 11, 1, 255}, {85, 125, 48, 124}, {94, 127, 46, 255}},
    {BlendMode::saturation,
     {200, 40, 90, 255},
     {90, 90, 90, 255},
     {90, 90, 90, 255}},
    {BlendMode::saturation,
     {200, 40, 90, 255},
     {37, 235, 140, 255},
     {62, 222, 145, 255}},
    {BlendMode::saturation,
     {255, 255, 0, 255},
     {134, 162, 106, 255},
     {99, 200, 0, 255}},
    {BlendMode::saturation,
     {255, 255, 0, 255},
     {149, 219, 233, 255},
     {118, 232, 255, 255}},
    {BlendMode::color,
     {255, 94, 192, 255},
     {221, 132, 238, 255},
     {255, 121, 202, 255}},
    {BlendMode::color, {255, 255, 0, 255}, {151, 92, 142, 255}, {129, 129, 0, 255}},
    {BlendMode::color,
     {255, 255, 159, 255},
     {255, 255, 255, 255},
     {255, 255, 9, 255}},
    {BlendMode::color, {8, 16, 6, 16}, {250, 255, 254, 255}, {253, 255, 1, 255}},
    {BlendMode::luminosity,
     {255, 255, 0, 255},
     {124, 47, 215, 255},
     {235, 219, 255, 255}},
    {BlendMode::luminosity,
     {255, 255, 255, 255},
     {189, 101, 19, 247},
     {255, 0, 1, 255}},
};

auto tRecordedHslLimits = nano::test("Canvas/Blend/limitsOfTheHslModes") = []
{
    for (const auto& recorded: recordedColours)
        check(blend(recorded.backdrop, recorded.ink, fullCoverage, recorded.mode)
              == recorded.expected);
};

auto tInvisibleInk = nano::test("Canvas/Blend/invisibleInkKeepsTheBytes") = []
{
    for (auto number = firstSeparable; number <= lastHsl; ++number)
        for (auto alpha: {BitmapAlpha::premultiplied, BitmapAlpha::ignored})
            check(
                blend(
                    backdrop, Rgba8 {}, fullCoverage, *blendModeNamed(number), alpha)
                == backdrop);
};

auto tRecordedShading = nano::test("Canvas/Blend/bytesOfAShading") = []
{
    check(blendShading(Rgba8 {15, 122, 29, 126},
                       Rgba8 {24, 33, 30, 57},
                       fullCoverage,
                       39,
                       BlendMode::sourceIn)
          == Rgba8 {14, 106, 27, 111});
    check(blendShading(Rgba8 {0, 3, 19, 27},
                       Rgba8 {44, 52, 47, 77},
                       fullCoverage,
                       62,
                       BlendMode::sourceOut)
          == Rgba8 {9, 13, 25, 37});
    check(blendShading(Rgba8 {6, 25, 21, 57},
                       Rgba8 {134, 135, 125, 225},
                       fullCoverage,
                       243,
                       BlendMode::destinationOver)
          == Rgba8 {105, 125, 114, 224});
};

auto tUncovered = nano::test("Canvas/Blend/uncoveredPixelsKeepTheirBytes") = []
{
    for (const auto& recorded: recordedModes)
        for (auto alpha: {BitmapAlpha::premultiplied, BitmapAlpha::ignored})
        {
            auto canvas = ColorCanvas {3, 1, alpha};
            canvas.setFillColor(0.6, 0.3, 0.9, 0.7);
            canvas.fillRect({0, 0, 3, 1});
            canvas.setBlendMode(*blendModeNamed(recorded.mode));
            canvas.setFillColor(0.2, 0.8, 0.4, 0.5);
            canvas.fillRect({1, 0, 1, 1});

            check(canvas.getBitmap().at(0, 0) == backdrop);
            check(canvas.getBitmap().at(2, 0) == backdrop);
        }
};

struct Recording
{
    Vector<Scene> scenes;
    Records records;
};

std::optional<Recording> loadRecording(const std::string& test,
                                       const std::string& name)
{
    auto directory =
        dataDirectory("EACP_CANVAS_HELDOUT_DIR", EACP_CANVAS_HELDOUT_DIR);
    auto recording = Recording {};

    if (directory)
        recording = {readScenes(*directory / (name + ".txt")),
                     readRecords(*directory / (name + ".bin"))};

    if (!recording.scenes.empty() && !recording.records.empty())
        return recording;

    reportSkipped(test,
                  "no " + name + ".txt and " + name
                      + ".bin; set EACP_CANVAS_HELDOUT_DIR");
    return std::nullopt;
}

void checkExactCoverage(const std::string& test,
                        const std::string& name,
                        const std::string& root,
                        int firstMode,
                        int lastMode)
{
    auto recording = loadRecording(test, name);

    if (!recording)
        return;

    for (auto mode = firstMode; mode <= lastMode; ++mode)
    {
        auto group = root + "/" + std::to_string(mode);
        auto result = compareExactCoverage(
            recording->scenes, recording->records, group, root + "/", root + "cov/");
        checkResult(result, {group, true, 0, 0, "pixels of exact coverage"});
    }
}

struct Measured
{
    int differingPixels = 0;
    int worstDifference = 0;
};

// `measured` holds one entry per mode, from `firstMode` up.
template <std::size_t Count>
void checkGradients(const std::string& test,
                    const std::string& name,
                    const std::string& root,
                    int firstMode,
                    const std::array<Measured, Count>& measured)
{
    auto recording = loadRecording(test, name);

    if (!recording)
        return;

    auto mode = firstMode;

    for (const auto& bound: measured)
    {
        checkExpectation(recording->scenes,
                         recording->records,
                         {root + "/" + std::to_string(mode),
                          false,
                          bound.differingPixels,
                          bound.worstDifference,
                          "path clip coverage and near ties"});
        ++mode;
    }
}

using SeparableGradients = std::array<Measured, lastSeparable - firstSeparable + 1>;
using HslGradients = std::array<Measured, lastHsl - firstHsl + 1>;
using PorterDuffGradients =
    std::array<Measured, lastPorterDuff - firstPorterDuff + 1>;

auto tProbe = nano::test("Canvas/Blend/probe") = []
{
    checkExactCoverage(
        "Canvas/Blend/probe", "b1-probe2", "bp", firstPorterDuff, lastPorterDuff);
};

auto tHeldOut = nano::test("Canvas/Blend/heldOut") = []
{
    checkExactCoverage("Canvas/Blend/heldOut",
                       "b1-heldout1",
                       "hb",
                       firstPorterDuff,
                       lastPorterDuff);
};

auto tSeparableProbe = nano::test("Canvas/Blend/separableProbe") = []
{
    checkExactCoverage("Canvas/Blend/separableProbe",
                       "b2-probe1",
                       "bp",
                       firstSeparable,
                       lastSeparable);
};

auto tSeparableHeldOut = nano::test("Canvas/Blend/separableHeldOut") = []
{
    checkExactCoverage("Canvas/Blend/separableHeldOut",
                       "b2-heldout1",
                       "hb",
                       firstSeparable,
                       lastSeparable);
};

auto tHslProbe = nano::test("Canvas/Blend/hslProbe") = []
{
    checkExactCoverage(
        "Canvas/Blend/hslProbe", "b3-probe1", "bp", firstHsl, lastHsl);
};

auto tHslHeldOut = nano::test("Canvas/Blend/hslHeldOut") = []
{
    checkExactCoverage(
        "Canvas/Blend/hslHeldOut", "b3-heldout1", "hb", firstHsl, lastHsl);
};

auto tHslProbeGradients = nano::test("Canvas/Blend/hslProbeGradients") = []
{
    checkGradients("Canvas/Blend/hslProbeGradients",
                   "b3-probe1",
                   "bpgradient",
                   firstHsl,
                   HslGradients {{{8, 2}, {9, 53}, {6, 1}, {3, 2}}});
};

auto tHslHeldOutGradients = nano::test("Canvas/Blend/hslHeldOutGradients") = []
{
    checkGradients("Canvas/Blend/hslHeldOutGradients",
                   "b3-heldout1",
                   "hbgradient",
                   firstHsl,
                   HslGradients {{{3, 2}, {12, 86}, {6, 2}, {5, 2}}});
};

auto tSeparableProbeGradients =
    nano::test("Canvas/Blend/separableProbeGradients") = []
{
    checkGradients("Canvas/Blend/separableProbeGradients",
                   "b2-probe1",
                   "bpgradient",
                   firstSeparable,
                   SeparableGradients {{{9, 108},
                                        {8, 1},
                                        {10, 1},
                                        {7, 1},
                                        {8, 1},
                                        {7, 52},
                                        {4, 3},
                                        {4, 5},
                                        {14, 1},
                                        {6, 1},
                                        {2, 1}}});
};

auto tSeparableHeldOutGradients =
    nano::test("Canvas/Blend/separableHeldOutGradients") = []
{
    checkGradients("Canvas/Blend/separableHeldOutGradients",
                   "b2-heldout1",
                   "hbgradient",
                   firstSeparable,
                   SeparableGradients {{{14, 5},
                                        {7, 1},
                                        {7, 1},
                                        {4, 2},
                                        {6, 103},
                                        {6, 115},
                                        {4, 10},
                                        {5, 1},
                                        {6, 2},
                                        {7, 2},
                                        {4, 123}}});
};

auto tProbeGradients = nano::test("Canvas/Blend/probeGradients") = []
{
    checkGradients("Canvas/Blend/probeGradients",
                   "b1-probe2",
                   "bpgradient",
                   firstPorterDuff,
                   PorterDuffGradients {{{9, 1},
                                         {6, 1},
                                         {4, 2},
                                         {2, 1},
                                         {3, 1},
                                         {6, 1},
                                         {4, 1},
                                         {3, 1},
                                         {3, 1},
                                         {8, 4}}});
};

auto tHeldOutGradients = nano::test("Canvas/Blend/heldOutGradients") = []
{
    checkGradients("Canvas/Blend/heldOutGradients",
                   "b1-heldout1",
                   "hbgradient",
                   firstPorterDuff,
                   PorterDuffGradients {{{12, 3},
                                         {6, 1},
                                         {6, 1},
                                         {2, 1},
                                         {5, 1},
                                         {3, 1},
                                         {5, 2},
                                         {7, 3},
                                         {7, 1},
                                         {12, 1}}});
};
} // namespace CanvasBlendTests
