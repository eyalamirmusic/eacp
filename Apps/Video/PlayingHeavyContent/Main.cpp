#include <eacp/Core/App/Args.h>
#include <eacp/Graphics/Graphics.h>
#include <eacp/Text/TextRenderer.h>
#include <eacp/Video/Decode/Player.h>
#include <eacp/Video/SyntheticClip.h>
#include <eacp/VideoView/VideoView.h>

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>

#include <Gallery/Demo.h>

namespace PlayingHeavyContentDemo
{
using namespace eacp;

namespace
{
constexpr auto windowWidth = 960;
constexpr auto windowHeight = 600;

// The scrub bar's strip along the bottom of the view, in logical points.
constexpr auto scrubHeight = 28.0f;
constexpr auto scrubInset = 16.0f;

// Ten seconds of 1080p30, which is a real decode load rather than a token one.
Video::SyntheticClipOptions clipOptions()
{
    auto options = Video::SyntheticClipOptions {};
    options.width = 1920;
    options.height = 1080;
    options.fps = 30;
    options.duration = 10.0;
    return options;
}

struct PlaybackOptions
{
    FilePath clip;

    // `PlayingHeavyContent <clip> <seconds>` plays for that long, logs one
    // summary line and quits. That is how comparable decode numbers are taken
    // across a change: reading them off the HUD by eye is neither repeatable nor
    // loggable, and this is a GUI-subsystem binary with no console to print to.
    double seconds = 0.0;
};

// A path on the command line if given — that is how to point the sample at real
// heavy content — otherwise a generated clip, encoded once into the user's
// cache directory and reused from then on. Nothing is read from the source
// tree, so no media has to be committed to run this.
FilePath resolveVideoPath(const FilePath& given)
{
    if (!given.empty())
        return given;

    logMessage("No file given — generating a synthetic 1080p clip (first run "
               "only; cached afterwards).");

    return Video::cachedSyntheticClip(clipOptions());
}

std::string formatted(const char* format, ...)
{
    char buffer[256] = {};

    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);

    return buffer;
}

Graphics::WindowOptions windowOptions()
{
    auto options = Graphics::WindowOptions {};
    options.width = windowWidth;
    options.height = windowHeight;
    options.title = "eacp Video Playback";
    return options;
}
} // namespace

// A player view with a scrub bar and a stats HUD.
//
// The scrub bar is the point of the sample: the same stream is driven two ways.
// Normally the attached Player runs the clock off the display link; while the
// bar is being dragged the app takes the playhead over with setPosition,
// exactly as an editing timeline would.
//
// The HUD is there because "does this keep up" is not a question you can answer
// by looking at the picture. Skipped rising with a full queue means presentation
// is the bottleneck; starved rising with an empty queue means decode is.
struct PlaybackView final : Video::VideoView
{
    explicit PlaybackView(double benchmarkLimitToUse)
        : benchmarkLimit(benchmarkLimitToUse)
    {
        setHandlesMouseEvents(true);
    }

    // Unhooks from the stream while it is still alive. The base destructor
    // cannot do this: by the time it runs, `stream` below has already gone.
    ~PlaybackView() override { detach(); }

    Graphics::Rect scrubArea() const
    {
        auto bounds = getLocalBounds();
        return {scrubInset,
                bounds.h - scrubHeight - scrubInset,
                bounds.w - scrubInset * 2.0f,
                scrubHeight};
    }

    void update(Threads::FrameTime frameTime) override
    {
        VideoView::update(frameTime);

        // Exponentially smoothed, so the number is readable rather than
        // flickering with every refresh.
        if (frameTime.delta > 0.0)
        {
            auto instant = 1.0 / frameTime.delta;
            smoothedFps =
                smoothedFps > 0.0 ? smoothedFps * 0.9 + instant * 0.1 : instant;
        }

        runBenchmark(frameTime.time);
    }

    // Reports only what happened inside the measurement window. The stream's
    // counters run from open(), so the frames decoded while the window was
    // still being created belong to no rate at all and are subtracted out.
    void runBenchmark(double now)
    {
        if (benchmarkLimit <= 0.0)
            return;

        if (windowStart < 0.0)
        {
            windowStart = now;
            atWindowStart = player.stream().stats();
            return;
        }

        ++renderedFrames;

        auto elapsed = now - windowStart;

        if (elapsed < benchmarkLimit)
            return;

        auto stats = player.stream().stats();
        const auto& info = player.stream().info();

        logMessage(formatted(
            "benchmark %dx%d %.0f fps | %.1f s | decode %.1f fps | render %.1f "
            "fps | skipped %llu | starved %llu | %s",
            info.width,
            info.height,
            info.frameRate,
            elapsed,
            (double) (stats.decoded - atWindowStart.decoded) / elapsed,
            (double) renderedFrames / elapsed,
            (unsigned long long) (stats.skipped - atWindowStart.skipped),
            (unsigned long long) (stats.starved - atWindowStart.starved),
            lastFrameWasZeroCopy() ? "zero-copy" : "cpu copy"));

        Apps::quit();
    }

    void drawScrubBar(Sprites::SpriteRenderer& sprites)
    {
        auto area = scrubArea();
        auto duration = player.stream().info().duration;
        auto progress =
            duration > 0.0 ? (float) (player.position() / duration) : 0.0f;

        sprites.fillRect(area, {0.0f, 0.0f, 0.0f, 0.45f});

        auto played = area;
        played.w = area.w * progress;
        sprites.fillRect(played, {0.25f, 0.7f, 1.0f, 0.9f});

        sprites.drawRect(area, {1.0f, 1.0f, 1.0f, 0.35f}, 1.0f);

        // A dot on the playhead, so the position is readable even when the
        // played portion is too short to see.
        auto dot = Graphics::Rect {
            area.x + area.w * progress - 3.0f, area.y - 2.0f, 6.0f, area.h + 4.0f};
        sprites.fillRect(dot, {1.0f, 1.0f, 1.0f, 0.95f});
    }

    void drawHud(GPU::RenderPass& pass, Sprites::SpriteRenderer& sprites)
    {
        const auto& info = player.stream().info();
        auto stats = player.stream().stats();

        const std::string lines[] = {
            formatted("%dx%d  %.0f fps  %.1fs%s",
                      info.width,
                      info.height,
                      info.frameRate,
                      info.duration,
                      info.rotationDegrees != 0
                          ? formatted("  rot %d", info.rotationDegrees).c_str()
                          : ""),
            formatted("render  %.1f fps", smoothedFps),
            formatted("decoded %llu   skipped %llu   starved %llu",
                      (unsigned long long) stats.decoded,
                      (unsigned long long) stats.skipped,
                      (unsigned long long) stats.starved),
            formatted("queue   %d/%d", stats.queued, stats.depth),
            formatted("upload  %s",
                      lastFrameWasZeroCopy() ? "zero-copy" : "cpu copy"),
            formatted("%.2f / %.2f s  %s",
                      player.position(),
                      info.duration,
                      player.isPlaying() ? "playing" : "paused"),
        };

        auto bounds = getLocalBounds();
        hud.setViewport({bounds.w, bounds.h}, backingScale());
        hud.begin();

        auto lineStep = hud.lineHeight();
        auto widest = 0.0f;

        for (const auto& line: lines)
            widest = std::max(widest, hud.measure(line));

        constexpr auto padding = 8.0f;
        auto panel =
            Graphics::Rect {scrubInset,
                            scrubInset,
                            widest + padding * 2.0f,
                            lineStep * (float) std::size(lines) + padding * 2.0f};

        sprites.fillRect(panel, {0.0f, 0.0f, 0.0f, 0.55f});
        sprites.drawRect(panel, {1.0f, 1.0f, 1.0f, 0.2f}, 1.0f);

        auto baseline = panel.y + padding + hud.ascent();

        for (const auto& line: lines)
        {
            hud.draw(line, {panel.x + padding, baseline}, {0.85f, 0.95f, 1.0f});
            baseline += lineStep;
        }

        // After the sprite draws, so the text lands on top of the panel.
        hud.flush(pass);
    }

    void drawOverlay(GPU::RenderPass& pass,
                     Sprites::SpriteRenderer& sprites,
                     const Graphics::Rect&) override
    {
        drawScrubBar(sprites);
        drawHud(pass, sprites);
    }

    void mouseDown(const Graphics::MouseEvent& event) override
    {
        if (scrubArea().contains(event.pos))
        {
            scrubbing = true;
            wasPlaying = player.isPlaying();
            player.pause();
            scrubTo(event.pos.x);
            return;
        }

        if (player.isPlaying())
            player.pause();
        else
            player.play();
    }

    void mouseDragged(const Graphics::MouseEvent& event) override
    {
        if (scrubbing)
            scrubTo(event.pos.x);
    }

    void mouseUp(const Graphics::MouseEvent&) override
    {
        if (!scrubbing)
            return;

        scrubbing = false;

        if (wasPlaying)
            player.play();
    }

    void scrubTo(float x)
    {
        auto area = scrubArea();
        auto duration = player.stream().info().duration;

        if (area.w <= 0.0f || duration <= 0.0)
            return;

        auto fraction = std::clamp((x - area.x) / area.w, 0.0f, 1.0f);
        player.setPosition(duration * fraction);
        repaint();
    }

    Video::FrameStream stream;
    Video::Player player {stream};
    Text::TextRenderer hud {12.0f};

    double smoothedFps = 0.0;
    bool scrubbing = false;
    bool wasPlaying = false;

    const double benchmarkLimit;
    double windowStart = -1.0;
    std::uint64_t renderedFrames = 0;
    Video::FrameStream::Stats atWindowStart;
};

struct PlaybackApp
{
    explicit PlaybackApp(const PlaybackOptions& options)
        : view(options.seconds)
    {
        auto path = resolveVideoPath(options.clip);

        if (path.empty() || !view.stream.open(path))
        {
            logMessage("Could not open video: " + path.str());
            Apps::quit(1);
            return;
        }

        view.setFit(Video::VideoView::Fit::Contain);
        view.attach(view.player);
        view.player.setLooping(true);
        view.player.play();
    }

    PlaybackView view;
    Graphics::Window window {view, windowOptions()};
};
} // namespace PlayingHeavyContentDemo

EACP_DEMO(PlayingHeavyContent)
{
    Apps::setCommandLineArgs(argc, argv);

    auto options = PlaybackOptions {};

    auto cli = Args::Parser {"PlayingHeavyContent",
                             "Plays a video with a scrub bar and a decode HUD."};
    cli.positional(options.clip,
                   "clip",
                   "the video to play; without one, a synthetic 1080p clip is "
                   "generated and cached");
    cli.positional(options.seconds,
                   "seconds",
                   "play for this long, log one benchmark line and quit")
        .atLeast(0.0);

    if (auto code = cli.exitCodeFor(cli.parse()))
        return *code;

    return Apps::run<PlaybackApp>(options);
}
