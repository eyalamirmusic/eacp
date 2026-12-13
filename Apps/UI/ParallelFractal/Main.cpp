#include <eacp/Core/Maths/Maths.h>
#include <eacp/Core/Threads/ThreadPool.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/UI/UI.h>

#include <Gallery/Demo.h>
#include <Gallery/HostSnapshot.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

// Fractal bands as ThreadPool tasks: on workers where there are threads, one per
// main-loop turn where there are none (a web build without THREADS). The main
// thread never waits on a worker, which a browser's main thread may not do.

namespace ParallelFractalDemo
{
using namespace eacp;

namespace
{
using UI::Color;

constexpr auto imageWidth = 480;
constexpr auto imageHeight = 320;
constexpr auto bandRows = 16;
constexpr auto bandCount = imageHeight / bandRows;
constexpr auto passesPerZoom = 36;
constexpr auto frameHistory = 150;

constexpr auto zoomCentreX = -0.743643887037151;
constexpr auto zoomCentreY = 0.131825904205330;

enum class Mode
{
    Desktop,
    WebOneThread,
    WebThreads
};

Mode currentMode()
{
    if (!Platform::isWeb())
        return Mode::Desktop;

    return Platform::hasThreads() ? Mode::WebThreads : Mode::WebOneThread;
}

// A browser starts a pthread only once its main thread yields, except for the
// workers the page started with (EACP_WEB_PTHREAD_POOL_SIZE, defined for a
// THREADS link), so the pool asks for no more than those.
int availableWorkers()
{
    auto workers = Threads::ThreadPool::defaultThreadCount();

#ifdef EACP_WEB_PTHREAD_POOL_SIZE
    workers = std::min(workers, EACP_WEB_PTHREAD_POOL_SIZE);
#endif

    return workers;
}

int webWorkerPoolSize()
{
#ifdef EACP_WEB_PTHREAD_POOL_SIZE
    return EACP_WEB_PTHREAD_POOL_SIZE;
#else
    return 4;
#endif
}

struct FractalView
{
    double scale = 3.0;
    int maxIterations = 200;
};

FractalView viewForPass(int pass)
{
    auto step = pass % passesPerZoom;
    return {3.0 * std::pow(0.78, step), 400 + 90 * step};
}

std::uint8_t toByte(double value)
{
    return (std::uint8_t) std::clamp(value * 255.0, 0.0, 255.0);
}

// A smooth escape count through a cosine palette; the set itself is black.
void writeColour(std::uint8_t* pixel, double smoothCount, bool inside)
{
    if (inside)
    {
        pixel[0] = pixel[1] = pixel[2] = 0;
        pixel[3] = 255;
        return;
    }

    auto t = smoothCount * 0.035;
    auto channel = [t](double phase)
    { return 0.5 + 0.5 * std::cos(Maths::twoPi * (t + phase)); };

    pixel[0] = toByte(channel(0.0));
    pixel[1] = toByte(channel(0.15));
    pixel[2] = toByte(channel(0.3));
    pixel[3] = 255;
}

struct Band
{
    Graphics::ImageData pixels = Graphics::ImageData(imageWidth * bandRows * 4);
    std::int64_t iterations = 0;
};

// Every bandCount-th row from `band`, so each band costs about the same however
// the set falls across the picture.
int imageRow(int band, int row)
{
    return band + row * bandCount;
}

// Pure, so a worker can run it with nothing shared.
Band renderBand(FractalView view, int band)
{
    auto result = Band {};
    auto pixelSize = view.scale / (double) imageWidth;
    auto left = zoomCentreX - view.scale * 0.5;
    auto top = zoomCentreY - pixelSize * imageHeight * 0.5;

    for (auto row = 0; row < bandRows; ++row)
    {
        auto ci = top + pixelSize * (double) imageRow(band, row);

        for (auto x = 0; x < imageWidth; ++x)
        {
            auto cr = left + pixelSize * (double) x;
            auto zr = 0.0;
            auto zi = 0.0;
            auto n = 0;

            while (n < view.maxIterations && zr * zr + zi * zi < 256.0)
            {
                auto nextR = zr * zr - zi * zi + cr;
                zi = 2.0 * zr * zi + ci;
                zr = nextR;
                ++n;
            }

            auto inside = n == view.maxIterations;
            auto smooth =
                inside ? 0.0
                       : (double) n + 1.0 - std::log2(std::log2(zr * zr + zi * zi));

            writeColour(&result.pixels[(row * imageWidth + x) * 4], smooth, inside);
            result.iterations += n;
        }
    }

    return result;
}

// The zoom, kept on the main thread: which band goes out next, how many are
// out, and what each pass took on how many workers.
struct FractalRender
{
    explicit FractalRender(int workersToUse)
        : workers(workersToUse)
        , pool({.threadCount = std::max(workersToUse, 1)})
    {
        startPass();
    }

    // A whole pass is queued at once, the pool capping it at its threads; one
    // worker is one band out at a time, each finished band sending the next.
    void startPass()
    {
        ++pass;
        nextBand = 0;
        bandsDone = 0;
        passIterations = 0;
        passOnOneWorker = oneWorker && workers > 1;
        passWorkers = passOnOneWorker ? 1 : workers;
        view = viewForPass(pass);
        clock.restart();
        fill();
    }

    void fill()
    {
        auto limit = passOnOneWorker ? 1 : bandCount;

        while (inFlight < limit && nextBand < bandCount)
            submit(nextBand++);
    }

    void submit(int band)
    {
        ++inFlight;
        auto result = std::make_shared<Band>();

        auto work = [result, bandView = view, band]
        { *result = renderBand(bandView, band); };
        auto deliver = [this, result, band] { finished(band, *result); };

        pool.submit(Threads::PoolTask {.work = work, .onMainThread = deliver});
    }

    void finished(int band, const Band& result)
    {
        --inFlight;
        ++bandsDone;
        passIterations += result.iterations;
        copyRows(band, result.pixels);
        changed = true;

        if (bandsDone < bandCount)
        {
            fill();
            return;
        }

        recordPass();
        startPass();
    }

    void copyRows(int band, const Graphics::ImageData& rows)
    {
        constexpr auto rowBytes = imageWidth * 4;

        for (auto row = 0; row < bandRows; ++row)
        {
            auto from = rows.begin() + row * rowBytes;
            std::copy(from,
                      from + rowBytes,
                      pixels.begin() + imageRow(band, row) * rowBytes);
        }
    }

    // Passes differ in depth, so they are compared by iterations a second,
    // summed over every pass of each kind.
    void recordPass()
    {
        lastPass = {passIterations, clock.elapsedMilliseconds()};
        lastPassWorkers = passWorkers;
        (passOnOneWorker ? oneWorkerTotal : allWorkersTotal).add(lastPass);
    }

    double elapsedMs() const { return clock.elapsedMilliseconds(); }

    struct Throughput
    {
        void add(const Throughput& other)
        {
            iterations += other.iterations;
            ms += other.ms;
        }

        double millionsPerSecond() const
        {
            return ms > 0.0 ? (double) iterations / (ms * 1000.0) : 0.0;
        }

        std::int64_t iterations = 0;
        double ms = 0.0;
    };

    int workers = 0;
    bool oneWorker = false;
    bool changed = false;

    int pass = 0;
    int nextBand = 0;
    int bandsDone = 0;
    int inFlight = 0;
    bool passOnOneWorker = false;
    int passWorkers = 0;
    std::int64_t passIterations = 0;
    FractalView view;
    Time::Stopwatch clock;

    Throughput lastPass;
    int lastPassWorkers = 0;
    Throughput oneWorkerTotal;
    Throughput allWorkersTotal;

    Graphics::ImageData pixels = Graphics::ImageData(imageWidth * imageHeight * 4);

    // Last, so it goes first: its threads joined and its undelivered
    // callbacks, which name this, dropped before anything they touch.
    Threads::ThreadPool pool;
};

// The frame times the host's display link reported, newest last.
struct FrameClock
{
    void add(double seconds)
    {
        frames.add(seconds * 1000.0);

        if (frames.size() > frameHistory)
            frames.erase(frames.begin());
    }

    // Over the frames of the last second.
    template <typename Visit>
    void forRecentSecond(Visit&& visit) const
    {
        auto total = 0.0;

        for (auto i = frames.size() - 1; i >= 0 && total < 1000.0; --i)
        {
            total += frames[i];
            visit(frames[i]);
        }
    }

    int framesPerSecond() const
    {
        auto count = 0;
        forRecentSecond([&count](double) { ++count; });
        return count;
    }

    double worstMs() const
    {
        auto worst = 0.0;
        forRecentSecond([&worst](double ms) { worst = std::max(worst, ms); });
        return worst;
    }

    Vector<double> frames;
};

Color frameColour(double ms)
{
    if (ms > 34.0)
        return {0.86f, 0.25f, 0.22f, 1.f};

    if (ms > 20.0)
        return {0.92f, 0.65f, 0.15f, 1.f};

    return {0.25f, 0.7f, 0.4f, 1.f};
}

struct ModeText
{
    std::string heading;
    Vector<std::string> lines;
    Color tint;
};

ModeText describeMode(int workers)
{
    switch (currentMode())
    {
        case Mode::WebOneThread:
            return {
                "One thread: Platform::hasThreads() is false in this build",
                {"The pool has no workers, so each band runs on the browser's main "
                 "loop between frames: the",
                 "spinner stutters, the frame strip turns red, and a pass takes "
                 "longer.",
                 "The threaded build is its own app, ParallelFractalThreads "
                 "(the demo's WEB_THREADS). Build and open it with",
                 "    cmake --build <web build dir> --target "
                 "ParallelFractalThreads-run",
                 "which serves it on localhost cross-origin isolated (COOP and "
                 "COEP), as SharedArrayBuffer needs;",
                 Strings::format(
                     "file:// and a plain static host cannot run it. "
                     "It starts {} workers (EACP_WEB_PTHREAD_POOL_SIZE).",
                     webWorkerPoolSize())},
                {0.92f, 0.65f, 0.15f, 1.f}};

        case Mode::WebThreads:
            return {
                Strings::format("Threads: {} workers, Web Workers sharing the "
                                "program's memory",
                                workers),
                {"This page is cross-origin isolated (COOP and COEP), so it has "
                 "SharedArrayBuffer and",
                 "Platform::hasThreads() is true: each band runs on a worker and "
                 "the spinner keeps its pace.",
                 "\"One worker\" renders a pass on one, the baseline for the "
                 "speed-up.",
                 "The one-thread build is the same demo in the web Gallery, linked "
                 "without THREADS:",
                 "    cmake --build <web build dir> --target web-gallery-run    "
                 "then pick ParallelFractal",
                 Strings::format("Workers start with the page: "
                                 "-DEACP_WEB_PTHREAD_POOL_SIZE=<n> (now {}).",
                                 webWorkerPoolSize())},
                {0.25f, 0.7f, 0.4f, 1.f}};

        case Mode::Desktop:
            break;
    }

    return {Strings::format("Threads: {} workers, one per core. Threads are "
                            "always on outside the web",
                            workers),
            {"Each band runs on a ThreadPool worker and the main thread only "
             "copies finished bands in.",
             "\"One worker\" renders a pass on one, the baseline for the "
             "speed-up.",
             "On the web (emcmake) this demo builds two ways: in the web Gallery "
             "with one thread",
             "(web-gallery-run, pick ParallelFractal), where the bands share the "
             "main loop and the spinner",
             "stutters; and as ParallelFractalThreads, linked THREADS, whose "
             "ParallelFractalThreads-run",
             "serves it cross-origin isolated, as the workers' SharedArrayBuffer "
             "needs."},
            {0.31f, 0.45f, 0.9f, 1.f}};
}

// Which build this is and how to get the other, in a box of its own.
struct ModePanel final : UI::Component
{
    explicit ModePanel(int workers)
        : text(describeMode(workers))
    {
    }

    void paint(UI::Graphics& g) override
    {
        const auto& theme = getHostTheme();
        auto area = getLocalBounds();

        g.setColour(theme.get(UI::ThemeKeys::panel));
        g.fillRoundedRect(area, 8.f);
        g.setColour(text.tint);
        g.fillRect({area.x, area.y + 4.f, 6.f, area.h - 8.f});

        auto content = area.inset(18.f, 10.f);
        g.setFontSize(16.f);
        g.setColour(theme.get(UI::ThemeKeys::text));
        g.drawText(text.heading, content.removeFromTop(24.f));

        g.setFontSize(13.f);

        for (const auto& line: text.lines)
        {
            auto isCommand = line.starts_with("    ");
            g.setColour(theme.get(isCommand ? UI::ThemeKeys::accent
                                            : UI::ThemeKeys::dimText));
            g.drawText(line, content.removeFromTop(19.f));
        }
    }

    ModeText text;
};

struct Picture final : UI::Component
{
    explicit Picture(FractalRender& renderToShow)
        : render(renderToShow)
    {
    }

    void paint(UI::Graphics& g) override
    {
        if (render.changed || image == nullptr)
        {
            image = getHost()->getImageCache().get(
                Graphics::Image {imageWidth, imageHeight, render.pixels});
            render.changed = false;
        }

        g.setColour({0.f, 0.f, 0.f, 1.f});
        g.fillRect(getLocalBounds());
        g.drawImage(image, getLocalBounds());
    }

    FractalRender& render;
    UI::ImageRef image;
};

// Dots round a circle, turned by the frame's own delta: a late frame is a jump.
struct Spinner final : UI::Component
{
    void paint(UI::Graphics& g) override
    {
        constexpr auto dots = 12;
        auto area = getLocalBounds();
        auto centre = area.center();
        auto radius = std::min(area.w, area.h) * 0.5f - 10.f;
        auto accent = getHostTheme().get(UI::ThemeKeys::accent);

        for (auto i = 0; i < dots; ++i)
        {
            auto turn = angle + Maths::twoPi * (float) i / (float) dots;
            auto size = 6.f + 8.f * (float) i / (float) dots;
            auto x = centre.x + radius * std::cos(turn) - size * 0.5f;
            auto y = centre.y + radius * std::sin(turn) - size * 0.5f;

            g.setColour({accent.r, accent.g, accent.b, (float) (i + 1) / dots});
            g.fillRoundedRect({x, y, size, size}, size * 0.5f);
        }
    }

    float angle = 0.f;
};

// The last frame times as bars, 50 ms full height.
struct FrameStrip final : UI::Component
{
    explicit FrameStrip(const FrameClock& clockToShow)
        : clock(clockToShow)
    {
    }

    void paint(UI::Graphics& g) override
    {
        auto area = getLocalBounds();
        g.setColour(getHostTheme().get(UI::ThemeKeys::panel));
        g.fillRect(area);

        auto barWidth = area.w / (float) frameHistory;
        auto x = area.right() - barWidth * (float) clock.frames.size();

        for (auto ms: clock.frames)
        {
            auto height = area.h * (float) std::min(ms / 50.0, 1.0);
            g.setColour(frameColour(ms));
            g.fillRect(
                {x, area.bottom() - height, std::max(barWidth - 1.f, 1.f), height});
            x += barWidth;
        }

        g.setColour(getHostTheme().get(UI::ThemeKeys::dimText));
        auto frameAt60 = area.bottom() - area.h * (16.7f / 50.f);
        g.drawLine({area.x, frameAt60}, {area.right(), frameAt60});
    }

    const FrameClock& clock;
};

std::string describeSpeedUp(const FractalRender& render)
{
    if (render.workers == 0)
        return "No workers: every band ran on the main thread.";

    auto one = render.oneWorkerTotal.millionsPerSecond();
    auto all = render.allWorkersTotal.millionsPerSecond();

    if (one <= 0.0 || all <= 0.0)
        return "Speed-up: render a pass on one worker to measure it.";

    return Strings::format("Speed-up: {:.0f} M iterations/s on one worker, {:.0f} "
                           "on {}: {:.1f}x",
                           one,
                           all,
                           render.workers,
                           all / one);
}

std::string describeWorkers(const FractalRender& render, int count)
{
    if (render.workers == 0)
        return "the main loop";

    return count == 1 ? "1 worker" : Strings::format("{} workers", count);
}

struct DemoRoot final : UI::Component
{
    DemoRoot()
        : panel(render.workers)
        , picture(render)
        , strip(frames)
    {
        title.setFontSize(20.f);
        oneWorker.setToggleable(true);
        oneWorker.onClick = [this]
        { render.oneWorker = oneWorker.getToggleState(); };

        for (auto* label: {&frameRate, &progress, &lastPass, &speedUp})
            label->setThemeColour(UI::ThemeKeys::text);

        addChildren({title,
                     panel,
                     picture,
                     spinner,
                     strip,
                     frameRate,
                     progress,
                     lastPass,
                     speedUp,
                     oneWorker});

        oneWorker.setVisible(render.workers > 1);
        updateReadouts();
    }

    void resized() override
    {
        auto area = getLocalBounds().inset(16.f);
        title.setBounds(area.removeFromTop(30.f));
        area.removeFromTop(6.f);
        panel.setBounds(area.removeFromTop(160.f));
        area.removeFromTop(16.f);

        picture.setBounds(
            area.removeFromLeft((float) imageWidth).withHeight((float) imageHeight));
        area.removeFromLeft(24.f);

        auto row = area.removeFromTop(130.f);
        spinner.setBounds(row.removeFromLeft(130.f));
        row.removeFromLeft(16.f);
        strip.setBounds(row.withHeight(100.f).withY(row.y + 15.f));

        area.removeFromTop(12.f);

        for (auto* line: {&frameRate, &progress, &lastPass, &speedUp})
            line->setBounds(area.removeFromTop(24.f));

        area.removeFromTop(10.f);
        oneWorker.setBounds(area.removeFromTop(30.f).withWidth(160.f));
    }

    void tick(double seconds)
    {
        frames.add(seconds);
        spinner.angle += (float) seconds * Maths::twoPi * 0.6f;
        updateReadouts();

        spinner.repaint();
        strip.repaint();

        if (render.changed)
            picture.repaint();
    }

    void updateReadouts()
    {
        frameRate.setText(
            Strings::format("{} fps, worst frame in the last second {:.0f} ms",
                            frames.framesPerSecond(),
                            frames.worstMs()));

        progress.setText(
            Strings::format("Pass {}: band {} of {} on {}, {:.0f} ms so far",
                            render.pass,
                            render.bandsDone,
                            bandCount,
                            describeWorkers(render, render.passWorkers),
                            render.elapsedMs()));

        if (render.pass > 1)
            lastPass.setText(
                Strings::format("Last pass: {:.0f} ms on {}, {:.0f} M iterations/s",
                                render.lastPass.ms,
                                describeWorkers(render, render.lastPassWorkers),
                                render.lastPass.millionsPerSecond()));

        speedUp.setText(describeSpeedUp(render));
    }

    FractalRender render {availableWorkers()};
    FrameClock frames;

    UI::Label title {"Parallel fractal: a ThreadPool, with and without threads"};
    ModePanel panel;
    Picture picture;
    Spinner spinner;
    FrameStrip strip;
    UI::Label frameRate;
    UI::Label progress;
    UI::Label lastPass {"Last pass: none finished yet"};
    UI::Label speedUp;
    UI::Button oneWorker {"One worker"};
};

struct DemoHost final : UI::HostFor<DemoRoot>
{
    DemoHost()
        : HostFor({.fontPointSize = 13.f})
    {
        setContinuous(true);
    }

    void update(Threads::FrameTime frame) override { root.tick(frame.delta); }
};

Graphics::WindowOptions makeOptions()
{
    return {.title = "eacp UI — parallel fractal",
            .width = 1180,
            .height = 600,
            .minWidth = 900,
            .minHeight = 560};
}
} // namespace
} // namespace ParallelFractalDemo

EACP_DEMO(ParallelFractal)
{
    Console::print(describeMode(availableWorkers()).heading);

    return Gallery::runOrSnapshot<DemoHost>(
        argc,
        argv,
        "ParallelFractal",
        "A fractal rendered through a ThreadPool beside a spinner.",
        makeOptions());
}
