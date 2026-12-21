#include "Common.h"

#include <eacp/Core/Utils/Logging.h>
#include <eacp/GPU/Upscaling/TemporalJitter.h>
#include <eacp/GPU/Upscaling/TemporalUpscaler.h>

#include <cmath>
#include <cstdint>
#include <functional>
#include <numbers>

// The temporal upscaler: its jitter sequence on the CPU, the Device's fallback
// switch, and both paths: the compute fallback, forced on every device, and the
// platform's upscaler where the device has one (the native cases). Its input is filled from the CPU
// each frame by evaluating a pattern where the jittered projection would have
// sampled it, and its output is compared with the pattern at output pixel
// centres: a constant comes through unchanged, a static pattern converges, a
// moving one converges along its motion vectors, and a reset history forgets.
//
// The GPU cases self-skip without a device.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace TemporalUpscalerTests
{
namespace
{
constexpr auto inputSide = 64;
constexpr auto outputSide = 128;
constexpr auto convergenceFrames = 16;

struct Rgb
{
    float r = 0.f;
    float g = 0.f;
    float b = 0.f;
};

// Takes a position in input UV units.
using Pattern = std::function<Rgb(float u, float v)>;

Pattern constantPattern(const Rgb& value)
{
    return [value](float, float) { return value; };
}

Rgb smoothPattern(float u, float v)
{
    constexpr auto turn = 2.f * std::numbers::pi_v<float>;

    return {0.5f + 0.4f * std::sin(turn * 6.f * u) * std::cos(turn * 5.f * v),
            0.5f + 0.4f * std::cos(turn * 7.f * u + 1.f),
            0.5f + 0.4f * std::sin(turn * (4.f * u + 6.f * v))};
}

Pattern movedPattern(float shiftU)
{
    return [shiftU](float u, float v) { return smoothPattern(u - shiftU, v); };
}

float halfToFloat(std::uint16_t bits)
{
    auto sign = (bits & 0x8000) != 0 ? -1.f : 1.f;
    auto exponent = (bits >> 10) & 0x1f;
    auto mantissa = (float) (bits & 0x3ff);

    if (exponent == 0)
        return sign * std::ldexp(mantissa, -24);

    if (exponent == 31)
        return sign * INFINITY;

    return sign * std::ldexp(mantissa + 1024.f, exponent - 25);
}

float absDifference(const Rgb& a, const Rgb& b)
{
    return (std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b)) / 3.f;
}

// Mean over output pixels at least `border` pixels from every edge.
float meanError(const Vector<Rgb>& image, const Pattern& pattern, int border = 0)
{
    auto sum = 0.f;
    auto count = 0;

    for (auto y = border; y < outputSide - border; ++y)
    {
        for (auto x = border; x < outputSide - border; ++x)
        {
            auto u = ((float) x + 0.5f) / (float) outputSide;
            auto v = ((float) y + 0.5f) / (float) outputSide;
            sum += absDifference(image[y * outputSide + x], pattern(u, v));
            ++count;
        }
    }

    return sum / (float) count;
}

float largestError(const Vector<Rgb>& image, const Rgb& expected)
{
    auto largest = 0.f;

    for (auto& pixel: image)
        largest = std::max(largest, absDifference(pixel, expected));

    return largest;
}

// What one unjittered input frame gives when stretched bilinearly.
Vector<Rgb> bilinearOfOneFrame(const Pattern& pattern)
{
    auto texelAt = [&](int x, int y)
    {
        x = std::clamp(x, 0, inputSide - 1);
        y = std::clamp(y, 0, inputSide - 1);
        return pattern(((float) x + 0.5f) / (float) inputSide,
                       ((float) y + 0.5f) / (float) inputSide);
    };

    auto lerp = [](const Rgb& a, const Rgb& b, float t)
    {
        return Rgb {
            a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t};
    };

    auto image = Vector<Rgb> {};

    for (auto y = 0; y < outputSide; ++y)
    {
        for (auto x = 0; x < outputSide; ++x)
        {
            auto scale = (float) inputSide / (float) outputSide;
            auto px = ((float) x + 0.5f) * scale - 0.5f;
            auto py = ((float) y + 0.5f) * scale - 0.5f;
            auto x0 = (int) std::floor(px);
            auto y0 = (int) std::floor(py);
            auto fx = px - (float) x0;
            auto fy = py - (float) y0;
            auto top = lerp(texelAt(x0, y0), texelAt(x0 + 1, y0), fx);
            auto bottom = lerp(texelAt(x0, y0 + 1), texelAt(x0 + 1, y0 + 1), fx);
            image.add(lerp(top, bottom, fy));
        }
    }

    return image;
}

enum class Path
{
    fallback,
    native
};

// Forces the compute fallback, or lifts it, for upscalers made while it lives.
struct ChosenPath
{
    explicit ChosenPath(Path path)
        : wasForced(Device::shared().isUpscalerFallbackForced())
    {
        Device::shared().setUpscalerFallback(path == Path::fallback);
    }

    ~ChosenPath() { Device::shared().setUpscalerFallback(wasForced); }

    bool wasForced;
};

bool canRun(Path path)
{
    return hasDevice()
           && (path == Path::fallback || Device::shared().supportsNativeUpscaling());
}

const char* nameOf(Path path)
{
    return path == Path::fallback ? "fallback" : "native";
}

TemporalUpscalerDescriptor makeDescriptor()
{
    return {.inputWidth = inputSide,
            .inputHeight = inputSide,
            .outputWidth = outputSide,
            .outputHeight = outputSide,
            .colour = TextureFormat::RGBA32Float,
            .motion = TextureFormat::RG32Float};
}

Texture makeInput(TextureFormat format, int channels)
{
    auto zeros = Vector<float> {};
    zeros.resize(inputSide * inputSide * channels);
    return Device::shared().makeTexture(
        {.width = inputSide, .height = inputSide, .format = format}, zeros.data());
}

// One upscaler and its textures, fed a frame at a time.
struct Harness
{
    explicit Harness(Path pathToUse = Path::fallback)
        : path(pathToUse)
    {
        runner.setBounds({0.f, 0.f, 4.f, 4.f});
    }

    bool isValid() const
    {
        return upscaler.isValid() && colour.isValid() && depth.isValid()
               && motion.isValid() && output.isValid();
    }

    // motionUv is every pixel's motion vector, in input UV units.
    void step(const Pattern& pattern, Maths::Vec2 motionUv = {}, bool reset = false)
    {
        auto jitter = temporalJitter(frameIndex++, phases);
        fillColour(pattern, jitter);
        fillMotion(motionUv);

        runner.draw = [&](Frame& frame)
        {
            auto keepDepth = RenderPassDescriptor {};
            keepDepth.depthAction = GPU::DepthAction::Keep;
            {
                auto pass = frame.beginPass(depth, keepDepth);
            }

            upscaler.encode(frame,
                            {.colour = colour,
                             .depth = depth,
                             .motion = motion,
                             .output = output,
                             .jitter = jitter,
                             .motionScale = motionScale,
                             .resetHistory = reset});
        };

        runner.renderToImage(1.f);
    }

    void steps(int count, const Pattern& pattern)
    {
        for (auto index = 0; index < count; ++index)
            step(pattern);
    }

    Vector<Rgb> readOutput() const
    {
        auto halves = Vector<std::uint16_t> {};
        halves.resize(outputSide * outputSide * 4);
        output.read(halves.data());

        auto image = Vector<Rgb> {};

        for (auto index = 0; index < outputSide * outputSide; ++index)
        {
            auto texel = &halves[index * 4];
            image.add({halfToFloat(texel[0]),
                       halfToFloat(texel[1]),
                       halfToFloat(texel[2])});
        }

        return image;
    }

    ChosenPath path;
    Maths::Vec2 motionScale {1.f, 1.f};
    TemporalUpscaler upscaler {Device::shared(), makeDescriptor()};

    Texture colour = makeInput(TextureFormat::RGBA32Float, 4);
    Texture motion = makeInput(TextureFormat::RG32Float, 2);

    Texture depth =
        Device::shared().makeTexture({.width = inputSide,
                                      .height = inputSide,
                                      .format = TextureFormat::RGBA8Unorm,
                                      .renderTarget = true,
                                      .sampleableDepth = true});

    Texture output =
        Device::shared().makeTexture({.width = outputSide,
                                      .height = outputSide,
                                      .format = TextureFormat::RGBA16Float,
                                      .computeWrite = true});

    Testing::FrameRunner runner {1, true};
    int phases = temporalJitterPhaseCount(inputSide, outputSide);
    int frameIndex = 0;

private:
    // Where the jittered projection puts pixel (x, y)'s sample: the scene moves
    // by `jitter` pixels, so the pixel sees what sat `jitter` before it.
    void fillColour(const Pattern& pattern, Maths::Vec2 jitter)
    {
        auto texels = Vector<float> {};

        for (auto y = 0; y < inputSide; ++y)
        {
            for (auto x = 0; x < inputSide; ++x)
            {
                auto u = ((float) x + 0.5f - jitter.x) / (float) inputSide;
                auto v = ((float) y + 0.5f - jitter.y) / (float) inputSide;
                auto value = pattern(u, v);
                texels.add(value.r);
                texels.add(value.g);
                texels.add(value.b);
                texels.add(1.f);
            }
        }

        colour.update(texels.data());
    }

    void fillMotion(Maths::Vec2 motionUv)
    {
        auto texels = Vector<float> {};

        for (auto index = 0; index < inputSide * inputSide; ++index)
        {
            texels.add(motionUv.x);
            texels.add(motionUv.y);
        }

        motion.update(texels.data());
    }
};

bool near(float a, float b, float tolerance = 1e-5f)
{
    return std::abs(a - b) <= tolerance;
}
} // namespace

auto tJitterHaltonValues = test("TemporalJitter/haltonValues") = []
{
    check(near(haltonValue(1, 2), 0.5f));
    check(near(haltonValue(2, 2), 0.25f));
    check(near(haltonValue(3, 2), 0.75f));
    check(near(haltonValue(4, 2), 0.125f));
    check(near(haltonValue(1, 3), 1.f / 3.f));
    check(near(haltonValue(2, 3), 2.f / 3.f));
    check(near(haltonValue(3, 3), 1.f / 9.f));
    check(haltonValue(0, 2) == 0.f);
    check(haltonValue(5, 1) == 0.f);
};

auto tJitterPhaseCount = test("TemporalJitter/phaseCountGrowsWithTheRatio") = []
{
    check(temporalJitterPhaseCount(64, 128) == 32);
    check(temporalJitterPhaseCount(100, 150) == 18);
    check(temporalJitterPhaseCount(100, 100) == 8);
    check(temporalJitterPhaseCount(200, 100) == 8);
    check(temporalJitterPhaseCount(0, 100) == 8);
};

auto tJitterStartsAtHaltonOne = test("TemporalJitter/startsAtHaltonIndexOne") = []
{
    auto first = temporalJitter(0, 8);
    check(near(first.x, 0.f));
    check(near(first.y, 1.f / 3.f - 0.5f));

    auto second = temporalJitter(1, 8);
    check(near(second.x, -0.25f));
    check(near(second.y, 2.f / 3.f - 0.5f));
};

auto tJitterStaysInsideAPixel = test("TemporalJitter/staysInsideHalfAPixel") = []
{
    for (auto frame = 0; frame < 200; ++frame)
    {
        auto jitter = temporalJitter(frame, 32);
        check(jitter.x > -0.5f && jitter.x < 0.5f);
        check(jitter.y > -0.5f && jitter.y < 0.5f);
    }
};

auto tJitterRepeats = test("TemporalJitter/repeatsEveryPhaseCount") = []
{
    for (auto phases: {8, 18, 32})
    {
        for (auto frame = 0; frame < phases; ++frame)
        {
            check(temporalJitter(frame, phases)
                  == temporalJitter(frame + phases, phases));
            check(temporalJitter(frame, phases)
                  == temporalJitter(frame + 3 * phases, phases));
        }

        check(temporalJitter(-1, phases) == temporalJitter(phases - 1, phases));
        check(!(temporalJitter(0, phases) == temporalJitter(1, phases)));
    }
};

auto tJitterInClipSpace = test("TemporalJitter/clipSpaceFlipsY") = []
{
    auto clip = temporalJitterInClipSpace({0.5f, 0.25f}, 100, 50);
    check(near(clip.x, 0.01f));
    check(near(clip.y, -0.01f));

    auto empty = temporalJitterInClipSpace({0.5f, 0.25f}, 0, 50);
    check(empty.x == 0.f && empty.y == 0.f);
};

auto tUpscalerFallbackFlag = test("TemporalUpscaler/fallbackFlagToggles") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    auto wasForced = device.isUpscalerFallbackForced();

    device.setUpscalerFallback(true);
    check(device.isUpscalerFallbackForced());
    check(device.usesUpscalerFallback());

    device.setUpscalerFallback(false);
    check(!device.isUpscalerFallbackForced());
    check(device.usesUpscalerFallback() == !device.supportsNativeUpscaling());

    device.setUpscalerFallback(wasForced);
    check(device.usesUpscalerFallback()
          == (wasForced || !device.supportsNativeUpscaling()));
};

auto tUpscalerForcedFallbackIsCompute =
    test("TemporalUpscaler/forcedFallbackMakesTheComputePath") = []
{
    if (!hasDevice())
        return;

    auto harness = Harness {};
    check(harness.isValid());
    check(!harness.upscaler.isNative());
    check(harness.upscaler.getDescriptor().outputWidth == outputSide);
    check(harness.output.width() == outputSide);
    check(harness.output.height() == outputSide);
};

// The fallback is held to its own numbers; the platform's upscaler is held only
// to doing better than what it would replace.
float constantTolerance(Path path)
{
    return path == Path::fallback ? 0.005f : 0.02f;
}

void keepsAConstant(Path path)
{
    if (!canRun(path))
        return;

    auto harness = Harness {path};
    check(harness.isValid());

    auto value = Rgb {0.2f, 0.5f, 0.8f};
    auto pattern = constantPattern(value);

    harness.step(pattern);
    check(largestError(harness.readOutput(), value) < constantTolerance(path));

    harness.steps(7, pattern);
    check(largestError(harness.readOutput(), value) < constantTolerance(path));
}

void convergesOnAStaticPattern(Path path)
{
    if (!canRun(path))
        return;

    auto harness = Harness {path};
    check(harness.isValid());

    auto pattern = Pattern {smoothPattern};
    harness.step(pattern);
    auto firstError = meanError(harness.readOutput(), pattern, 2);

    harness.steps(convergenceFrames - 1, pattern);
    auto convergedError = meanError(harness.readOutput(), pattern, 2);
    auto bilinearError = meanError(bilinearOfOneFrame(pattern), pattern, 2);

    LOG("TemporalUpscaler ",
        nameOf(path),
        ", static: first frame ",
        firstError,
        ", converged ",
        convergedError,
        ", bilinear ",
        bilinearError);

    if (path == Path::fallback)
        check(convergedError < 0.012f);

    check(convergedError < 0.75f * firstError);
    check(convergedError < bilinearError);
}

void resetForgets(Path path)
{
    if (!canRun(path))
        return;

    auto harness = Harness {path};
    check(harness.isValid());

    harness.steps(convergenceFrames, Pattern {smoothPattern});

    auto value = Rgb {0.9f, 0.1f, 0.3f};
    harness.step(constantPattern(value), {}, true);
    check(largestError(harness.readOutput(), value) < constantTolerance(path));

    harness.steps(convergenceFrames, Pattern {smoothPattern});
    harness.upscaler.resetHistory();
    harness.step(constantPattern(value));
    check(largestError(harness.readOutput(), value) < constantTolerance(path));
}

void convergesAlongMotion(Path path, Maths::Vec2 motionScale = {1.f, 1.f})
{
    if (!canRun(path))
        return;

    auto pixel = 1.f / (float) inputSide;

    auto run = [&](Maths::Vec2 towardsLastFrame)
    {
        auto harness = Harness {path};
        harness.motionScale = motionScale;
        check(harness.isValid());

        auto motionUv = Maths::Vec2 {towardsLastFrame.x / motionScale.x,
                                     towardsLastFrame.y / motionScale.y};

        for (auto frame = 0; frame < convergenceFrames; ++frame)
            harness.step(movedPattern((float) frame * pixel), motionUv);

        auto last = movedPattern((float) (convergenceFrames - 1) * pixel);
        return meanError(harness.readOutput(), last, 4);
    };

    auto followed = run({-pixel, 0.f});
    auto reversed = run({pixel, 0.f});
    auto ignored = run({});

    LOG("TemporalUpscaler ",
        nameOf(path),
        ", moving (motion scale ",
        motionScale.x,
        "): with motion ",
        followed,
        ", reversed ",
        reversed,
        ", without ",
        ignored);

    if (path == Path::fallback)
        check(followed < 0.015f);

    check(followed < 0.5f * ignored);
    check(followed < 0.75f * reversed);
}

auto tUpscalerFallbackKeepsConstant =
    test("TemporalUpscaler/fallbackKeepsAConstant") = []
{ keepsAConstant(Path::fallback); };

auto tUpscalerFallbackConverges =
    test("TemporalUpscaler/fallbackConvergesOnAStaticPattern") = []
{ convergesOnAStaticPattern(Path::fallback); };

auto tUpscalerFallbackResets = test("TemporalUpscaler/fallbackResetForgets") = []
{ resetForgets(Path::fallback); };

auto tUpscalerFallbackFollowsMotion =
    test("TemporalUpscaler/fallbackConvergesAlongMotion") = []
{ convergesAlongMotion(Path::fallback); };

auto tUpscalerFallbackFollowsNegatedMotion =
    test("TemporalUpscaler/fallbackFollowsNegatedMotionWithAScale") = []
{ convergesAlongMotion(Path::fallback, {-1.f, -1.f}); };

auto tUpscalerNativeIsChosen =
    test("TemporalUpscaler/nativeIsChosenWhenSupported") = []
{
    if (!canRun(Path::native))
        return;

    auto harness = Harness {Path::native};
    check(harness.isValid());
    check(harness.upscaler.isNative());
};

auto tUpscalerNativeKeepsConstant =
    test("TemporalUpscaler/nativeKeepsAConstant") = []
{ keepsAConstant(Path::native); };

auto tUpscalerNativeConverges =
    test("TemporalUpscaler/nativeConvergesOnAStaticPattern") = []
{ convergesOnAStaticPattern(Path::native); };

auto tUpscalerNativeResets =
    test("TemporalUpscaler/nativeResetForgets") = [] { resetForgets(Path::native); };

auto tUpscalerNativeFollowsMotion =
    test("TemporalUpscaler/nativeConvergesAlongMotion") = []
{ convergesAlongMotion(Path::native); };

auto tUpscalerNativeFollowsNegatedMotion =
    test("TemporalUpscaler/nativeFollowsNegatedMotionWithAScale") = []
{ convergesAlongMotion(Path::native, {-1.f, -1.f}); };
} // namespace TemporalUpscalerTests
