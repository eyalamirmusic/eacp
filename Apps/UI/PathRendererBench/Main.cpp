#include <eacp/Core/App/Args.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/UI/UI.h>

#include <Gallery/Demo.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <numbers>
#include <optional>
#include <string>

namespace PathRendererBenchDemo
{
using namespace eacp;
using namespace eacp::UI;
using GPUWidgets::Path;
using GPUWidgets::StrokeStyle;

namespace
{
constexpr auto scale = 2.f;
constexpr auto canvasWidth = 1200.f;
constexpr auto canvasHeight = 800.f;
constexpr auto pi = std::numbers::pi_v<float>;

constexpr auto iconCount = 200;
constexpr auto knobCount = 60;
constexpr auto minimumFrames = 5;
constexpr auto gpuFrames = 24;

struct Geometry
{
    Path path;
    std::optional<StrokeStyle> stroke;
};

float fraction(float value)
{
    return value - std::floor(value);
}

float noise(int index)
{
    return fraction(std::sin((float) index * 12.9898f) * 43758.547f);
}

Point onCircle(Point centre, float radius, float angle)
{
    return {centre.x + std::sin(angle) * radius,
            centre.y - std::cos(angle) * radius};
}

Path polyline(std::initializer_list<Point> points, float size)
{
    auto path = Path {};

    for (const auto& point: points)
    {
        auto at = Point {point.x * size, point.y * size};

        if (path.isEmpty())
            path.moveTo(at);
        else
            path.lineTo(at);
    }

    return path;
}

Path star(float size)
{
    auto path = Path {};
    auto centre = Point {size * 0.5f, size * 0.5f};

    for (auto i = 0; i < 10; ++i)
    {
        auto radius = size * (i % 2 == 0 ? 0.48f : 0.2f);
        auto at = onCircle(centre, radius, pi * 0.2f * (float) i);

        if (i == 0)
            path.moveTo(at);
        else
            path.lineTo(at);
    }

    path.close();
    return path;
}

Path heart(float size)
{
    auto s = size;
    auto path = Path {};
    path.moveTo({s * 0.5f, s * 0.9f});
    path.cubicTo(-s * 0.2f, s * 0.45f, s * 0.2f, -s * 0.1f, s * 0.5f, s * 0.28f);
    path.cubicTo(s * 0.8f, -s * 0.1f, s * 1.2f, s * 0.45f, s * 0.5f, s * 0.9f);
    path.close();
    return path;
}

Geometry icon(int index, float size)
{
    auto box = Rect {size * 0.05f, size * 0.05f, size * 0.9f, size * 0.9f};
    auto line = StrokeStyle {.width = 2.f,
                             .cap = GPUWidgets::LineCap::Round,
                             .join = GPUWidgets::LineJoin::Round};
    auto path = Path {};

    switch (index % 8)
    {
        case 0:
            path.addRoundedRect(box, size * 0.2f);
            return {path, {}};
        case 1:
            path.addEllipse(box);
            return {path, {}};
        case 2:
            return {star(size), {}};
        case 3:
            path.addPieSegment(box, 0.f, pi * 1.5f, 0.6f);
            return {path, {}};
        case 4:
            return {heart(size), {}};
        case 5:
            return {polyline({{0.15f, 0.55f}, {0.4f, 0.8f}, {0.85f, 0.2f}}, size),
                    line};
        case 6:
            path.addEllipse(box);
            return {path, line};
        default:
            return {polyline({{0.1f, 0.7f},
                              {0.3f, 0.3f},
                              {0.5f, 0.6f},
                              {0.7f, 0.2f},
                              {0.9f, 0.5f}},
                             size),
                    line};
    }
}

float iconSize(int index)
{
    return 20.f + 20.f * fraction((float) index * 0.618034f);
}

Geometry stillIcon(int index, int)
{
    return icon(index, iconSize(index));
}

Geometry resizedIcon(int index, int frame)
{
    auto phase = (float) index * 0.37f + (float) frame * 0.618034f;

    return icon(index, iconSize(index) + 6.f * fraction(phase));
}

Geometry knob(int index, int frame)
{
    auto size = 40.f + (float) (index % 5) * 6.f;
    auto centre = Point {size * 0.5f, size * 0.5f};
    auto phase = (float) index * 0.7f + (float) frame * 0.05f;
    auto value = 0.525f + 0.475f * std::sin(phase);
    auto from = -pi * 0.75f;
    auto to = from + pi * 1.5f * value;
    auto path = Path {};

    if (index % 2 != 0)
    {
        auto radius = size * 0.42f;
        path.addCentredArc(centre.x, centre.y, radius, radius, 0.f, from, to, true);

        return {path, StrokeStyle {.width = 4.f, .cap = GPUWidgets::LineCap::Round}};
    }

    auto ring = Rect {size * 0.05f, size * 0.05f, size * 0.9f, size * 0.9f};
    path.addPieSegment(ring, from, to, 0.75f);

    auto tip = onCircle(centre, size * 0.38f, to);
    auto across = Point {std::cos(to) * 1.5f, std::sin(to) * 1.5f};
    path.moveTo({centre.x - across.x, centre.y - across.y});
    path.lineTo({tip.x - across.x, tip.y - across.y});
    path.lineTo({tip.x + across.x, tip.y + across.y});
    path.lineTo({centre.x + across.x, centre.y + across.y});
    path.close();

    return {path, {}};
}

Geometry waveform(int, int frame)
{
    constexpr auto columns = 500;

    auto heightAt = [frame](int column)
    {
        auto sample = column + frame;
        auto envelope = 0.15f + 0.85f * std::abs(std::sin((float) sample * 0.013f));

        return 98.f * envelope * (0.35f + 0.65f * noise(sample));
    };

    auto path = Path {};
    path.moveTo({0.f, 100.f - heightAt(0)});

    for (auto i = 1; i < columns; ++i)
        path.lineTo({(float) i * 2.f, 100.f - heightAt(i)});

    for (auto i = columns - 1; i >= 0; --i)
        path.lineTo({(float) i * 2.f, 100.f + heightAt(i)});

    path.close();

    return {path, {}};
}

Path curve(int frame)
{
    auto path = Path {};
    auto time = (float) frame;

    for (auto i = 0; i < 1000; ++i)
    {
        auto x = (float) i;
        auto y = 100.f + 60.f * std::sin(x * 0.02f + time * 0.1f)
                 + 25.f * std::sin(x * 0.11f - time * 0.17f)
                 + 10.f * std::sin(x * 0.37f + time * 0.3f);

        if (i == 0)
            path.moveTo({x, y});
        else
            path.lineTo({x, y});
    }

    return path;
}

Geometry hairline(int, int frame)
{
    return {curve(frame), StrokeStyle {.width = 1.f / scale}};
}

Geometry thickLine(int, int frame)
{
    return {curve(frame), StrokeStyle {.width = 2.f}};
}

Rect gridCell(int index)
{
    constexpr auto columns = 20;

    return {(float) (index % columns) * 60.f,
            (float) (index / columns) * 60.f,
            60.f,
            60.f};
}

Rect wholeCanvas(int)
{
    return {100.f, 100.f, 1000.f, 200.f};
}

struct Group
{
    int count = 0;
    std::function<Geometry(int, int)> geometry = [](int, int)
    { return Geometry {}; };
    std::function<Rect(int)> place = gridCell;
    bool changing = false;
    bool onCanvasWhenMixed = false;
};

enum class Mode
{
    Compute,
    Canvas,
    Mixed
};

std::string nameOf(Mode mode)
{
    if (mode == Mode::Mixed)
        return "Mixed";

    return mode == Mode::Canvas ? "Canvas" : "Compute";
}

struct Scene
{
    std::string name;
    Vector<Group> groups;
    bool freshHost = false;
    bool mixed = false;
};

struct Drawn final : Component
{
    Drawn() { shape.setBacking(PathShape::Backing::Mask); }

    void paint(UI::Graphics& g) override
    {
        g.setColour(Color::white());
        g.fillPath(shape);
    }

    void show(const Geometry& geometry)
    {
        if (geometry.stroke.has_value())
            shape.setStroke(geometry.path, *geometry.stroke);
        else
            shape.setPath(geometry.path);
    }

    PathShape shape {*this};
};

struct FrameCost
{
    double cpu = 0.0;
    double whole = 0.0;
};

// Times a frame of its own size inside each small renderToImage(), whose
// readback stays outside the measurement. A nested frame has no GPU timing, so
// that comes from frames rendered straight into the snapshot.
struct BenchHost final : ComponentHost
{
    BenchHost()
    {
        auto descriptor = GPU::TextureDescriptor {};
        descriptor.width = (int) (canvasWidth * scale);
        descriptor.height = (int) (canvasHeight * scale);
        descriptor.format = GPU::TextureFormat::BGRA8Unorm;
        descriptor.renderTarget = true;
        surface.emplace(GPU::Device::shared().makeTexture(descriptor));

        setBackgroundColour(Color::black());
        setBounds({0.f, 0.f, 8.f, 8.f});
        resized();
    }

    FrameCost renderFrame()
    {
        renderToImage(scale);
        return cost;
    }

    std::optional<double> renderForGpuTime()
    {
        auto& device = GPU::Device::shared();
        auto wholeBounds = Rect {0.f, 0.f, canvasWidth, canvasHeight};

        if (getLocalBounds().w != wholeBounds.w)
            setBounds(wholeBounds);

        nested = false;
        renderToImage(scale);
        nested = true;

        auto timedIndex = device.frameIndex();
        auto collecting = GPU::Frame {device, targetSurface(), scale};
        const auto& timings = device.lastFrameTimings();

        if (timings.frameIndex != timedIndex || timings.milliseconds <= 0.0)
            return {};

        return timings.milliseconds;
    }

    void render(GPU::Frame& outer) override
    {
        if (!nested)
        {
            ComponentHost::render(outer);
            return;
        }

        auto whole = Time::Stopwatch {};

        {
            auto frame = GPU::Frame {GPU::Device::shared(), targetSurface(), scale};

            whole.restart();
            ComponentHost::render(frame);
            cost.cpu = whole.elapsedMilliseconds();
        }

        cost.whole = whole.elapsedMilliseconds();

        outer.beginPass();
    }

private:
    GPU::OffscreenTarget targetSurface() const
    {
        return {.colorTexture = surface->nativeTexture()};
    }

    std::optional<GPU::Texture> surface;
    FrameCost cost;
    bool nested = true;
};

struct Stage
{
    Stage(const Scene& sceneToUse, Mode mode, int frame)
        : scene(sceneToUse)
    {
        host.setPathRenderer(mode == Mode::Canvas ? PathRenderer::Canvas
                                                  : PathRenderer::Compute);
        host.setRootComponent(root);
        root.setBounds({0.f, 0.f, canvasWidth, canvasHeight});

        for (const auto& group: scene.groups)
        {
            for (auto i = 0; i < group.count; ++i)
            {
                auto& drawn = shapes.createNew();
                root.addAndMakeVisible(drawn);
                drawn.setBounds(group.place(i));

                if (mode == Mode::Mixed && group.onCanvasWhenMixed)
                    drawn.shape.setRenderer(PathRenderer::Canvas);
            }
        }

        setTime = show(frame, true);
    }

    double show(int frame, bool everything)
    {
        auto geometry = Vector<Geometry> {};
        auto targets = Vector<Drawn*> {};
        auto next = 0;

        for (const auto& group: scene.groups)
        {
            for (auto i = 0; i < group.count; ++i, ++next)
            {
                if (!everything && !group.changing)
                    continue;

                geometry.add(group.geometry(i, frame));
                targets.add(shapes[next]);
            }
        }

        auto stopwatch = Time::Stopwatch {};

        for (auto i = 0; i < targets.size(); ++i)
            targets[i]->show(geometry[i]);

        return stopwatch.elapsedMilliseconds();
    }

    const Scene& scene;
    Component root;
    OwnedVector<Drawn> shapes;
    BenchHost host;
    double setTime = 0.0;
};

struct Results
{
    void add(double setTime, const FrameCost& cost)
    {
        set.add(setTime);
        cpu.add(setTime + cost.cpu);
        whole.add(setTime + cost.whole);
    }

    void noteFaults(const ComponentHost& host)
    {
        dropped = std::max(dropped, host.getLastDroppedPathCount());
        shared = std::max(shared, host.getLastSharedMaskCount());
        meshed = std::max(meshed, host.getLastMeshedPathCount());
    }

    Time::Samples set;
    Time::Samples cpu;
    Time::Samples whole;
    Time::Samples gpu;

    int dropped = 0;
    int shared = 0;
    int meshed = 0;
};

struct Contender
{
    Mode mode = Mode::Compute;
    OwningPointer<Stage> stage;
    Results results;
};

struct Options
{
    std::string scene;
    std::string renderer;
    double seconds = 6.0;
    int frames = 240;
};

bool matches(const std::string& name, const std::string& filter)
{
    return filter.empty() || Strings::equalsCaseInsensitive(name, filter);
}

enum class Round
{
    WarmUp,
    Timed,
    GpuTimed
};

void runFrame(const Scene& scene, Contender& contender, int frame, Round round)
{
    if (scene.freshHost)
        contender.stage.create(scene, contender.mode, frame);

    auto& stage = *contender.stage;
    auto& results = contender.results;
    auto setTime = scene.freshHost ? stage.setTime : stage.show(frame, false);

    if (round == Round::GpuTimed)
    {
        if (auto gpu = stage.host.renderForGpuTime())
            results.gpu.add(*gpu);

        return;
    }

    auto cost = stage.host.renderFrame();

    if (round == Round::Timed)
    {
        results.add(setTime, cost);
        results.noteFaults(stage.host);
    }
}

void runRound(const Scene& scene,
              OwnedVector<Contender>& contenders,
              int frame,
              Round round)
{
    for (auto i = 0; i < contenders.size(); ++i)
        runFrame(scene, *contenders[(i + frame) % contenders.size()], frame, round);
}

std::string gpuCell(const Time::Samples& gpu, double percentile)
{
    if (gpu.isEmpty())
        return "-";

    return Strings::format("{:.3f}", gpu.percentile(percentile));
}

void print(const Scene& scene, const Contender& contender)
{
    const auto& results = contender.results;

    Console::print(
        Strings::format("{:<20} {:<8} {:>4} {:>8.3f} {:>9.3f} {:>9.3f} {:>9.3f} "
                        "{:>9.3f} {:>8} {:>8}",
                        scene.name,
                        nameOf(contender.mode),
                        results.cpu.size(),
                        results.set.median(),
                        results.cpu.median(),
                        results.cpu.percentile(0.95),
                        results.whole.median(),
                        results.whole.percentile(0.95),
                        gpuCell(results.gpu, 0.5),
                        gpuCell(results.gpu, 0.95)));

    if (results.dropped > 0 || results.shared > 0 || results.meshed > 0)
        Console::print(
            Strings::format("  not all masks were made: {} dropped, {} shared, "
                            "{} meshed",
                            results.dropped,
                            results.shared,
                            results.meshed));
}

void runScene(const Scene& scene, const Options& options)
{
    auto contenders = OwnedVector<Contender> {};
    auto modes = Vector<Mode> {Mode::Compute, Mode::Canvas};

    if (scene.mixed)
        modes.add(Mode::Mixed);

    for (auto mode: modes)
    {
        if (!matches(nameOf(mode), options.renderer))
            continue;

        auto& contender = contenders.createNew();
        contender.mode = mode;
        contender.stage.create(scene, mode, 0);
    }

    if (contenders.empty())
        return;

    auto warmupLimit = Time::MS {(std::int64_t) (options.seconds * 200.0)};
    auto limit = Time::MS {(std::int64_t) (options.seconds * 1000.0)};
    auto warmup = Time::Deadline {warmupLimit};
    auto frame = 1;

    for (auto i = 0; i < 2 || (i < 20 && !warmup.expired()); ++i)
        runRound(scene, contenders, frame++, Round::WarmUp);

    auto deadline = Time::Deadline {limit};

    for (auto i = 0;
         i < options.frames && (i < minimumFrames || !deadline.expired());
         ++i)
        runRound(scene, contenders, frame++, Round::Timed);

    for (auto i = 0; i < std::min(options.frames, gpuFrames); ++i)
        runRound(scene, contenders, frame++, Round::GpuTimed);

    for (const auto& contender: contenders)
        print(scene, *contender);
}

Vector<Scene> makeScenes()
{
    auto icons = Group {.count = iconCount, .geometry = stillIcon};
    icons.onCanvasWhenMixed = true;

    auto resizing = icons;
    resizing.geometry = resizedIcon;
    resizing.changing = true;

    auto belowIcons = [](int index)
    {
        auto cell = gridCell(index);
        cell.y += 600.f;
        return cell;
    };

    auto knobs = Group {
        .count = knobCount, .geometry = knob, .place = belowIcons, .changing = true};

    auto large = Group {
        .count = 1, .geometry = waveform, .place = wholeCanvas, .changing = true};

    auto thin = large;
    thin.geometry = hairline;

    auto thick = large;
    thick.geometry = thickLine;

    auto scenes = Vector<Scene> {};
    scenes.add({.name = "static", .groups = {icons}});
    scenes.add({.name = "first-frame", .groups = {icons}, .freshHost = true});
    scenes.add({.name = "first-frame-empty", .groups = {}, .freshHost = true});
    scenes.add({.name = "resize", .groups = {resizing}});
    scenes.add({.name = "knobs", .groups = {knobs}});
    scenes.add({.name = "waveform", .groups = {large}});
    scenes.add({.name = "curve-1px", .groups = {thin}});
    scenes.add({.name = "curve-2pt", .groups = {thick}});
    scenes.add({.name = "icons+knobs", .groups = {icons, knobs}, .mixed = true});

    return scenes;
}

void run(const Options& options)
{
    Console::print(Strings::format("{}, {:.0f}x{:.0f} points at scale {:.0f}, "
                                   "milliseconds per frame\n",
                                   GPU::Device::shared().name(),
                                   canvasWidth,
                                   canvasHeight,
                                   scale));

    Console::print(
        Strings::format("{:<20} {:<8} {:>4} {:>8} {:>9} {:>9} {:>9} {:>9} {:>8} "
                        "{:>8}",
                        "scene",
                        "masks",
                        "n",
                        "set",
                        "CPU",
                        "p95",
                        "to GPU end",
                        "p95",
                        "GPU",
                        "p95"));

    for (const auto& scene: makeScenes())
        if (matches(scene.name, options.scene))
            runScene(scene, options);
}
} // namespace
} // namespace PathRendererBenchDemo

EACP_DEMO(PathRendererBench)
{
    auto options = Options {};
    auto cli = Args::Parser {"PathRendererBench",
                             "Frames of a component tree under each path "
                             "renderer, timed offscreen."};
    cli.option("--scene", options.scene, "run this scene alone");
    cli.option("--renderer", options.renderer, "Compute, Canvas or Mixed alone");
    cli.option("--seconds", options.seconds, "time limit of each scene");
    cli.option("--frames", options.frames, "most frames of each scene");

    if (auto code = cli.exitCodeFor(cli.parse(argc, argv)))
        return *code;

    if (!GPU::Device::shared().isValid())
    {
        Console::print("PathRendererBench: no GPU device available; skipping.");
        return 0;
    }

    run(options);
    return 0;
}
