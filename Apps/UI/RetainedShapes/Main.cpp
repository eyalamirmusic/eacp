#include <eacp/Core/Utils/Strings.h>
#include <eacp/GPU/GPU.h>
#include <eacp/Text/TextRenderer.h>
#include <eacp/UI/Render/CoverageAtlas.h>
#include <eacp/UI/Render/DrawList.h>
#include <eacp/UI/Render/GradientRamps.h>
#include <eacp/UI/Render/ShapeBatch.h>

#include <Gallery/Demo.h>

#include <array>
#include <cmath>
#include <optional>

// ShapeBatch's retained blocks in an ordinary GPUView::render(): a few thousand
// static tiles that are recorded once and never again, a handful of spinning
// entities that change only their transform (each with a moon retained inside
// it), and immediate overlays drawn on top every frame. The view zooms in and
// out on its own, which costs one uniform. Drag to pan.
//
// The footer counts, per frame, the blocks reached, the ones whose draw code
// ran, the shape instances uploaded and the draws issued. After the first few
// frames the tiles cost nothing but their slot in one draw: no recording, no
// upload, and a spinner's motion is one transform per frame.

namespace RetainedShapesDemo
{
using namespace eacp;
using namespace Graphics;

namespace
{
using AffineTransform = GPUWidgets::AffineTransform;

constexpr auto background = Color {0.07f, 0.08f, 0.10f};
constexpr auto labelColor = Color::gray(0.92f);
constexpr auto tileColumns = 60;
constexpr auto tileRows = 40;
constexpr auto tileSpacing = 22.f;
constexpr auto tileSize = 16.f;
constexpr auto spinnerCount = 12;

Color tileColor(int column, int row)
{
    auto hue = (float) ((column * 7 + row * 13) % 36) / 36.f;

    return {0.25f + 0.5f * std::abs(std::sin(hue * Maths::twoPi)),
            0.25f + 0.5f * std::abs(std::sin(hue * Maths::twoPi + 2.1f)),
            0.25f + 0.5f * std::abs(std::sin(hue * Maths::twoPi + 4.2f)),
            1.f};
}

void drawTile(UI::ShapeBatch& shapes, int column, int row)
{
    auto x = (float) column * tileSpacing;
    auto y = (float) row * tileSpacing;
    auto color = tileColor(column, row);

    shapes.fillRect({x, y, tileSize, tileSize}, color.withAlpha(0.35f), 4.f);
    shapes.drawRect({x, y, tileSize, tileSize}, color, 1.5f, 4.f);
}

// A spinner in its own space, centred on the origin: its transform is what
// turns and places it.
void drawSpinner(UI::ShapeBatch& shapes, int index)
{
    auto color = tileColor(index * 5, index * 3);

    shapes.fillShadow({{-40.f, -12.f, 80.f, 24.f}, 12.f, {0.f, 4.f}, 10.f},
                      {0.f, 0.f, 0.f, 0.5f});
    shapes.fillRect({-40.f, -12.f, 80.f, 24.f}, color, 12.f);
    shapes.drawLine({-30.f, 0.f}, {30.f, 0.f}, background, 3.f);
}

void drawMoon(UI::ShapeBatch& shapes)
{
    shapes.fillRect({-6.f, -6.f, 12.f, 12.f}, {1.f, 1.f, 1.f, 0.9f}, 6.f);
}

struct RetainedShapesView final : GPU::GPUView
{
    RetainedShapesView()
    {
        setSampleCount(1);
        setHandlesMouseEvents(true);
        setContinuous(true);
    }

    void update(Threads::FrameTime time) override { seconds += (float) time.delta; }

    void mouseDown(const MouseEvent& event) override { lastMouse = event.pos; }

    void mouseDragged(const MouseEvent& event) override
    {
        pan.x += event.pos.x - lastMouse.x;
        pan.y += event.pos.y - lastMouse.y;
        lastMouse = event.pos;
    }

    void mouseMoved(const MouseEvent& event) override { pointer = event.pos; }

    void render(GPU::Frame& frame) override
    {
        auto size = frame.logicalSize();
        auto scale = frame.backingScale();
        auto pass = frame.beginPass({background});

        if (size.x <= 0.f || size.y <= 0.f)
            return;

        if (!shapes)
            shapes.emplace(atlas, ramps, size, scale, sampleCount());

        shapes->setLogicalSize(size);
        shapes->setPixelScale(scale);
        shapes->begin(pass, viewTransform());

        drawTiles();
        drawSpinners();

        shapes->setViewTransform({});
        drawOverlay(size);

        shapes->end();

        text.setViewport(size, scale);
        text.begin();
        drawStatus(size);
        text.flush(pass);
    }

    AffineTransform viewTransform() const
    {
        auto zoom = 1.f + 0.35f * std::sin(seconds * 0.5f);

        return AffineTransform::scaling(zoom, zoom)
            .then(AffineTransform::translation(pan.x + 20.f, pan.y + 20.f));
    }

    // Recorded on the first frame and never again: the key and version never
    // change, and the tile's transform is the identity.
    void drawTiles()
    {
        for (auto row = 0; row < tileRows; ++row)
        {
            for (auto column = 0; column < tileColumns; ++column)
            {
                auto id = (std::uint64_t) row * (std::uint64_t) tileColumns
                          + (std::uint64_t) column;

                if (auto tile = shapes->retain({id, 1}))
                    drawTile(*shapes, column, row);
            }
        }
    }

    // Recorded once each; only their transforms change from frame to frame,
    // and the moon's, relative to its spinner, is moved with it.
    void drawSpinners()
    {
        for (auto index = 0; index < spinnerCount; ++index)
        {
            auto angle = seconds * (0.4f + 0.15f * (float) index);
            auto column = index % 6;
            auto row = index / 6;
            auto centre =
                Point {120.f + 100.f * (float) column, 180.f + 260.f * (float) row};
            auto placement = AffineTransform::rotation(angle).then(
                AffineTransform::translation(centre.x, centre.y));
            auto id = std::uint64_t {1'000'000} + (std::uint64_t) index;

            if (auto spinner = shapes->retain({id, 1}, placement))
            {
                drawSpinner(*shapes, index);

                if (auto moon = shapes->retain(
                        {1, 1}, AffineTransform::translation(52.f, 0.f)))
                    drawMoon(*shapes);
            }
        }
    }

    // Immediate, in window space, on top of everything retained.
    void drawOverlay(Point size)
    {
        shapes->drawRect({pointer.x - 30.f, pointer.y - 30.f, 60.f, 60.f},
                         {1.f, 0.85f, 0.3f, 1.f},
                         2.f,
                         6.f);
        shapes->fillRect(
            {16.f, size.y - 96.f, 560.f, 80.f}, {0.f, 0.f, 0.f, 0.6f}, 10.f);
    }

    void drawStatus(Point size)
    {
        const auto& stats = shapes->getRetainStats();
        auto top = size.y - 96.f + 12.f + text.ascent();
        auto lines = std::array {Strings::concat("blocks reached ",
                                                 stats.visited,
                                                 "   recorded ",
                                                 stats.recorded,
                                                 "   held ",
                                                 shapes->getRetainedCount()),
                                 Strings::concat("instances changed ",
                                                 stats.instancesChanged,
                                                 "   uploaded ",
                                                 stats.instancesUploaded,
                                                 "   transforms changed ",
                                                 stats.transformsChanged),
                                 Strings::concat("draws: retained ",
                                                 stats.retainedDraws,
                                                 "   immediate ",
                                                 stats.immediateDraws,
                                                 "   (drag to pan)")};

        for (auto& line: lines)
        {
            text.draw(line, {30.f, top}, labelColor);
            top += text.lineHeight();
        }
    }

    UI::CoverageAtlas atlas;
    UI::GradientRamps ramps;
    std::optional<UI::ShapeBatch> shapes;
    Text::TextRenderer text {14.f};

    float seconds = 0.f;
    Point pan;
    Point lastMouse;
    Point pointer;
};

WindowOptions windowOptions()
{
    auto options = WindowOptions {};

    options.width = 1100;
    options.height = 760;
    options.title = "Retained Shapes";
    options.backgroundColor = background;

    return options;
}
} // namespace
} // namespace RetainedShapesDemo

EACP_DEMO(RetainedShapes)
{
    return runWindowedApp<RetainedShapesView>(windowOptions());
}
