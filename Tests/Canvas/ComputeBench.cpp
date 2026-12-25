// CanvasComputeBench executor|device repeats scenes.txt records.bin [more pairs]
//
// Times every scene on eacp-canvas and on ComputeCanvas (alpha scenes) or
// ComputeColorCanvas (rgba and opaque), `repeats` times each, and prints per
// scene the median of each, whether the bytes are identical, and where the
// compute canvas's median run spent its time (milliseconds). An error, or a
// device that is no longer valid, ends the run at once with exit code 3.
//
// CanvasComputeBench display repeats
//
// Times a ComputeColorCanvas shown in a frame, in median milliseconds: making the
// canvas, encoding the pass that shows it, and per scene redrawing and flushing it,
// with the median of each part on its own.

#include "Common.h"
#include "ComputeCommon.h"

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/TestSupport/GPUReadback.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>

using namespace CanvasTesting;

namespace
{
double secondsOf(auto&& body)
{
    auto started = std::chrono::steady_clock::now();
    body();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - started)
        .count();
}

struct Run
{
    double seconds = 0;
    double targetSeconds = 0;
    CanvasGPU::CoverageStatistics stats;
    Vector<std::uint8_t> bytes;
};

Mask pixelsOf(CanvasGPU::ComputeCanvas& canvas)
{
    return canvas.getMask();
}

ColorBitmap pixelsOf(CanvasGPU::ComputeColorCanvas& canvas)
{
    return canvas.getBitmap();
}

// False when the canvas refuses the scene.
template <typename CanvasType>
bool drawOnce(Run& run,
              const Scene& scene,
              const Records& records,
              CanvasGPU::Backend backend)
{
    auto pixels = std::optional<decltype(pixelsOf(std::declval<CanvasType&>()))> {};
    auto isDrawn = false;
    run.seconds = secondsOf(
        [&]
        {
            auto canvas = CanvasType {scene.width, scene.height, backend};
            isDrawn = replayOn(canvas, scene, records);
            run.targetSeconds = secondsOf([&] { pixels = pixelsOf(canvas); });
            run.stats = canvas.statistics();
        });
    run.bytes = bytesOf(*pixels);
    return isDrawn;
}

using DisplayCanvas = CanvasGPU::ComputeColorCanvas;

void fillOpaqueRect(DisplayCanvas& canvas, const Canvas::Rect& rect)
{
    canvas.setBlendMode(Canvas::BlendMode::copy);
    canvas.setFillColor(0.9, 0.5, 0.1);
    canvas.fillRect(rect);
}

void fillDisc(DisplayCanvas& canvas,
              const Canvas::Rect& rect,
              Canvas::BlendMode mode)
{
    auto disc = Canvas::Path {};
    disc.addEllipse(rect);
    canvas.setBlendMode(mode);
    canvas.setFillColor(0.2, 0.4, 0.8);
    canvas.fill(disc);
}

void fillClearRect(DisplayCanvas& canvas, const Canvas::Rect& rect)
{
    canvas.setBlendMode(Canvas::BlendMode::normal);
    canvas.setFillColor(0.1, 0.7, 0.3, 0.5);
    canvas.fillRect(rect);
}

Canvas::Rect lowerRect(double size)
{
    return {0, 0, size, size * 0.6};
}

Canvas::Rect discRect(double size)
{
    return {size * 0.2, size * 0.2, size * 0.5, size * 0.6};
}

Canvas::Rect upperRect(double size)
{
    return {size * 0.5, size * 0.4, size * 0.4, size * 0.5};
}

void drawScaled(DisplayCanvas& canvas, double size)
{
    fillOpaqueRect(canvas, lowerRect(size));
    fillDisc(canvas, discRect(size), Canvas::BlendMode::luminosity);
    fillClearRect(canvas, upperRect(size));
}

void drawFixed(DisplayCanvas& canvas, double)
{
    drawScaled(canvas, 256);
}

void drawWhole(DisplayCanvas& canvas, double size)
{
    auto whole = Canvas::Rect {0, 0, size, size};
    fillOpaqueRect(canvas, whole);
    fillDisc(canvas, whole, Canvas::BlendMode::luminosity);
    fillClearRect(canvas, whole);
}

void drawRects(DisplayCanvas& canvas, double size)
{
    fillOpaqueRect(canvas, lowerRect(size));
    fillClearRect(canvas, upperRect(size));
}

void drawNormalDisc(DisplayCanvas& canvas, double size)
{
    fillDisc(canvas, discRect(size), Canvas::BlendMode::normal);
}

void fillDiscBox(DisplayCanvas& canvas, const Canvas::Rect& rect)
{
    canvas.setBlendMode(Canvas::BlendMode::normal);
    canvas.setFillColor(0.2, 0.4, 0.8);
    canvas.fillRect(rect);
}

void drawDiscBox(DisplayCanvas& canvas, double size)
{
    fillDiscBox(canvas, discRect(size));
}

// 256 x 32 on the 256 pixel canvas, 1024 x 64 on the 1024 pixel one.
Canvas::Rect flatRect(double size)
{
    return {0, size / 4, size, size < 1024 ? 32.0 : 64.0};
}

void drawFlatDisc(DisplayCanvas& canvas, double size)
{
    fillDisc(canvas, flatRect(size), Canvas::BlendMode::normal);
}

void drawFlatBox(DisplayCanvas& canvas, double size)
{
    fillDiscBox(canvas, flatRect(size));
}

void drawFlatLines(DisplayCanvas& canvas, double size)
{
    auto lower = size / 4 + 0.5;
    auto upper = lower + 1.0;
    auto lines = Canvas::Path {};
    lines.moveTo({0, lower});
    lines.lineTo({size, upper});
    lines.lineTo({size, lower});
    lines.lineTo({0, upper});
    lines.close();
    canvas.setBlendMode(Canvas::BlendMode::normal);
    canvas.setFillColor(0.2, 0.4, 0.8);
    canvas.fill(lines);
}

struct DisplayScene
{
    const char* name;
    void (*draw)(DisplayCanvas& canvas, double size);
};

// Two rectangles and a luminosity ellipse, in proportion to the canvas, as on the
// 256 pixel canvas and over all of it; then the rectangles, and the ellipse with a
// normal blend. Then a wide flat ellipse. Each "box" is a rectangle over the bounds
// of the ellipse before it: the same paint without the coverage kernel. Last, two
// nearly flat edges across the canvas that cross in its middle.
constexpr DisplayScene displayScenes[] = {{"scaled", drawScaled},
                                          {"fixed", drawFixed},
                                          {"whole", drawWhole},
                                          {"rects", drawRects},
                                          {"disc", drawNormalDisc},
                                          {"disc box", drawDiscBox},
                                          {"flat", drawFlatDisc},
                                          {"flat box", drawFlatBox},
                                          {"flat lines", drawFlatLines}};

constexpr auto displayWarmUps = 5;

double medianMillisecondsOf(Vector<double> seconds)
{
    std::sort(seconds.begin(), seconds.end());
    return 1000 * seconds[seconds.size() / 2];
}

double medianMilliseconds(int repeats, auto&& secondsOfOne)
{
    for (auto i = 0; i < displayWarmUps; ++i)
        secondsOfOne();

    auto times = Vector<double> {};

    for (auto i = 0; i < repeats; ++i)
        times.add(secondsOfOne());

    return medianMillisecondsOf(times);
}

void timeRedraws(DisplayCanvas& canvas,
                 const DisplayScene& scene,
                 int size,
                 int repeats)
{
    auto total = Vector<double> {};
    auto drawing = Vector<double> {};
    auto uploading = Vector<double> {};
    auto submitting = Vector<double> {};
    auto onGpu = Vector<double> {};
    auto reading = Vector<double> {};
    auto submissions = 0;
    auto readbacks = 0;

    for (auto i = 0; i < displayWarmUps + repeats; ++i)
    {
        auto before = canvas.statistics();
        auto drawn = secondsOf([&] { scene.draw(canvas, size); });
        auto flushed = secondsOf([&] { canvas.flush(); });

        if (i < displayWarmUps)
            continue;

        const auto& after = canvas.statistics();
        total.add(drawn + flushed);
        drawing.add(drawn);
        uploading.add(after.uploadSeconds - before.uploadSeconds);
        submitting.add(after.coverageSeconds - before.coverageSeconds);
        onGpu.add(after.gpuSeconds - before.gpuSeconds);
        reading.add(after.readbackSeconds - before.readbackSeconds);
        submissions = after.submissions - before.submissions;
        readbacks = after.stateReadbacks - before.stateReadbacks;
    }

    std::printf("%dx%d %s: redraw %.3f | draw %.3f upload %.3f submit %.3f (gpu "
                "%.3f) readback %.3f ms | %d submissions, %d state readbacks\n",
                size,
                size,
                scene.name,
                medianMillisecondsOf(total),
                medianMillisecondsOf(drawing),
                medianMillisecondsOf(uploading),
                medianMillisecondsOf(submitting),
                medianMillisecondsOf(onGpu),
                medianMillisecondsOf(reading),
                submissions,
                readbacks);
}

constexpr auto framesPerSecond = 60;

// Redraws shown in frames, back to back or at 60 Hz: how long drawInto and the
// drawing before it hold the CPU, and from their start until the GPU has finished.
// The view's own off-screen frame waits as it ends, which the first leaves out.
void timeShown(DisplayCanvas& canvas,
               const DisplayScene& scene,
               int size,
               int repeats,
               bool isPaced)
{
    auto held = Vector<double> {};
    auto finished = Vector<double> {};
    auto before = canvas.statistics();

    for (auto i = 0; i < displayWarmUps + repeats; ++i)
    {
        auto started = Time::Instant::now();
        auto heldSeconds = 0.0;
        auto redraw = [&](GPU::Frame& frame)
        {
            heldSeconds = secondsOf(
                [&]
                {
                    {
                        auto pause = GPU::Frame::Pause {frame};
                        scene.draw(canvas, size);
                    }

                    canvas.drawInto(frame);
                });
        };
        auto total = secondsOf([&] { Testing::runBareFrame(redraw, (float) size); });

        if (i >= displayWarmUps)
        {
            held.add(heldSeconds);
            finished.add(total);
        }

        auto elapsed = (Time::Instant::now() - started).seconds();

        if (auto rest = 1.0 / framesPerSecond - elapsed; isPaced && rest > 0)
            Time::sleep(Time::MS {(int) (1000 * rest)});
    }

    const auto& after = canvas.statistics();
    std::printf("%dx%d %s shown %s: CPU held %.3f, finished %.3f, gpu %.3f ms\n",
                size,
                size,
                scene.name,
                isPaced ? "at 60 Hz" : "back to back",
                medianMillisecondsOf(held),
                medianMillisecondsOf(finished),
                1000 * (after.gpuSeconds - before.gpuSeconds)
                    / (displayWarmUps + repeats));
}

void timeDisplay(int size, int repeats)
{
    auto makeCanvas = [&]
    { return DisplayCanvas {size, size, CanvasGPU::Backend::device}; };
    auto makeOne = [&] { return secondsOf([&] { auto made = makeCanvas(); }); };
    auto making = medianMilliseconds(repeats, makeOne);

    auto canvas = makeCanvas();
    drawScaled(canvas, size);

    auto encode = [&]
    {
        auto seconds = 0.0;
        auto show = [&](GPU::Frame& frame)
        { seconds = secondsOf([&] { canvas.drawInto(frame); }); };
        Testing::runBareFrame(show, (float) size);
        return seconds;
    };
    auto encoding = medianMilliseconds(repeats, encode);

    std::printf("%dx%d: make %.3f, encode %.3f ms\n", size, size, making, encoding);

    for (const auto& scene: displayScenes)
        timeRedraws(canvas, scene, size, repeats);

    for (auto isPaced: {false, true})
        for (const auto& scene: displayScenes)
            timeShown(canvas, scene, size, repeats, isPaced);
}

int runDisplayBench(int repeats)
{
    if (!CanvasGPU::ComputeCanvas::hasDevice())
    {
        std::fprintf(stderr, "no GPU device\n");
        return 1;
    }

    std::printf("# adapter %s, median of %d\n",
                CanvasGPU::ComputeCanvas::deviceName().c_str(),
                repeats);

    for (auto size: {256, 1024})
        timeDisplay(size, repeats);

    return 0;
}
} // namespace

int main(int argc, char* argv[])
{
    if (argc == 3 && std::string_view {argv[1]} == "display")
        return runDisplayBench(std::max(1, std::atoi(argv[2])));

    if (argc < 5 || argc % 2 != 1)
    {
        std::fprintf(stderr,
                     "usage: CanvasComputeBench executor|device repeats scenes.txt "
                     "records.bin ...\n"
                     "       CanvasComputeBench display repeats\n");
        return 2;
    }

    auto useDevice = std::string_view {argv[1]} == "device";
    auto backend =
        useDevice ? CanvasGPU::Backend::device : CanvasGPU::Backend::executor;
    auto repeats = std::max(1, std::atoi(argv[2]));

    CanvasComputeCommon::requireWarpForBasicRenderDriver();

    if (useDevice)
    {
        if (!CanvasGPU::ComputeCanvas::hasDevice())
        {
            std::fprintf(stderr, "no GPU device\n");
            return 1;
        }

        CanvasComputeCommon::requireAdapter();
        CanvasComputeCommon::requireSameDevice("start");
    }

    std::printf("# backend %s adapter %s, median of %d\n",
                argv[1],
                useDevice ? CanvasGPU::ComputeCanvas::deviceName().c_str() : "-",
                repeats);
    std::printf("# scene width height cpu compute identical | fills submissions "
                "paints | edges plan upload submit gpu readback target | "
                "largest grant, thread used, submission bound, submission "
                "used; longest submission, its use\n");

    for (auto arg = 3; arg + 1 < argc; arg += 2)
    {
        auto scenes = readScenes(FilePath {argv[arg]});
        auto records = readRecords(FilePath {argv[arg + 1]});

        for (const auto& scene: scenes)
        {
            auto replayed = std::optional<std::pair<Vector<std::uint8_t>, int>> {};
            auto cpuTimes = Vector<double> {};

            for (auto r = 0; r < repeats; ++r)
                cpuTimes.add(
                    secondsOf([&] { replayed = replayBytes(scene, records); }));

            if (!replayed)
            {
                std::printf("%s unsupported\n", scene.name.c_str());
                continue;
            }

            const auto* expected = &replayed->first;
            std::sort(cpuTimes.begin(), cpuTimes.end());

            auto runs = Vector<Run> {};
            auto isRefused = false;

            try
            {
                for (auto r = 0; r < repeats && !isRefused; ++r)
                    if (isColorFormat(scene.format))
                        isRefused = !drawOnce<CanvasGPU::ComputeColorCanvas>(
                            runs.create(), scene, records, backend);
                    else
                        isRefused = !drawOnce<CanvasGPU::ComputeCanvas>(
                            runs.create(), scene, records, backend);
            }
            catch (const std::exception& error)
            {
                std::printf("%s error %s\n", scene.name.c_str(), error.what());
                CanvasComputeCommon::stopOnDeviceFailure(scene.name, error.what());
            }

            if (useDevice)
                CanvasComputeCommon::requireSameDevice(scene.name);

            if (isRefused)
            {
                std::printf("%s %d %d %.2f unsupportedOnCompute\n",
                            scene.name.c_str(),
                            scene.width,
                            scene.height,
                            1000 * cpuTimes[repeats / 2]);
                continue;
            }

            std::sort(runs.begin(),
                      runs.end(),
                      [](const Run& a, const Run& b)
                      { return a.seconds < b.seconds; });

            const auto& median = runs[runs.size() / 2];
            const auto& s = median.stats;
            auto differing = 0;
            auto channels = isColorFormat(scene.format) ? 4 : 1;

            for (auto i = 0; i < median.bytes.size(); ++i)
                if (median.bytes[i] != (*expected)[i] && differing++ < 4)
                    std::fprintf(stderr,
                                 "%s differs at %d %d channel %d: %d, not %d\n",
                                 scene.name.c_str(),
                                 i / channels % scene.width,
                                 i / channels / scene.width,
                                 i % channels,
                                 median.bytes[i],
                                 (*expected)[i]);
            auto ms = [](double seconds) { return 1000 * seconds; };

            std::printf(
                "%s %d %d %.2f %.2f %s | %d %d %d | %.2f %.2f %.2f %.2f %.2f "
                "%.2f %.2f | %lld %lld %lld %lld %.2f %lld\n",
                scene.name.c_str(),
                scene.width,
                scene.height,
                ms(cpuTimes[cpuTimes.size() / 2]),
                ms(median.seconds),
                median.bytes == *expected ? "yes" : "NO",
                s.fills,
                s.submissions,
                s.paints,
                ms(s.edgeSeconds),
                ms(s.planSeconds),
                ms(s.uploadSeconds),
                ms(s.coverageSeconds),
                ms(s.gpuSeconds),
                ms(s.readbackSeconds),
                ms(median.targetSeconds),
                (long long) s.largestGrant,
                (long long) s.largestThreadUsed,
                (long long) s.largestSubmissionBound,
                (long long) s.largestSubmissionUsed,
                ms(s.longestSubmission),
                (long long) s.longestSubmissionUsed);
            std::fflush(stdout);
        }
    }

    return 0;
}
