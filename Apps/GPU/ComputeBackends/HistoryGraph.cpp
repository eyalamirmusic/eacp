#include "HistoryGraph.h"

#include <eacp/Core/Utils/Format.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace ComputeBackendsDemo
{
namespace
{
constexpr auto keptBlocks = 1000;
constexpr auto blockWidth = 2.f;
constexpr auto fontSize = 11.f;
constexpr auto legendRowHeight = 18.f;
constexpr auto scaleWidth = 50.f;
constexpr auto missLaneHeight = 12.f;
constexpr auto missMarkHeight = 7.f;
constexpr auto readyMarkHeight = 2.f;
constexpr auto deadlineThickness = 2.f;

constexpr auto deadlineColour = Graphics::Color {1.f, 0.55f, 0.50f};
constexpr auto missedDeadlineColour = Graphics::Color {1.f, 0.25f, 0.25f};
constexpr auto missedBlockColour = Graphics::Color {1.f, 0.45f, 0.85f};

struct Gridline
{
    double milliseconds = 0.0;
    std::string_view label;
};

constexpr auto gridlines = std::array {Gridline {1e-4, "100 ns"},
                                       Gridline {1e-3, "1 us"},
                                       Gridline {1e-2, "10 us"},
                                       Gridline {1e-1, "100 us"},
                                       Gridline {1.0, "1 ms"},
                                       Gridline {10.0, "10 ms"},
                                       Gridline {100.0, "100 ms"}};

Graphics::Color colourOf(BackendKind backend)
{
    switch (backend)
    {
        case BackendKind::Gpu:
            return {0.30f, 0.60f, 1.f};
        case BackendKind::CpuGenerated:
            return {0.30f, 0.78f, 0.45f};
        case BackendKind::CpuInterpreted:
            return {0.93f, 0.68f, 0.25f};
        case BackendKind::CoreML:
            return {0.68f, 0.48f, 0.98f};
    }

    return Graphics::Color::white();
}

Graphics::Color readyColourOf(BackendKind backend)
{
    auto towardsWhite = [](float channel)
    { return channel + (1.f - channel) * 0.5f; };
    auto colour = colourOf(backend);
    return {towardsWhite(colour.r), towardsWhite(colour.g), towardsWhite(colour.b)};
}

float heightOf(double milliseconds, const UI::Rect& plot)
{
    const auto lowest = std::log10(gridlines.front().milliseconds);
    const auto highest = std::log10(gridlines.back().milliseconds);
    auto level = std::log10(std::max(milliseconds, gridlines.front().milliseconds));
    auto fraction = std::min((level - lowest) / (highest - lowest), 1.0);
    return plot.h * (float) fraction;
}

float yOf(double milliseconds, const UI::Rect& plot)
{
    return plot.bottom() - heightOf(milliseconds, plot);
}

// Draws a swatch and its name at the row's left, and takes them off it.
void paintKey(UI::Graphics& g,
              UI::Rect& row,
              const Graphics::Color& colour,
              float swatchHeight,
              std::string_view name)
{
    constexpr auto swatchWidth = 10.f;
    constexpr auto swatchGap = 5.f;
    constexpr auto keyGap = 18.f;

    auto swatch = row.removeFromLeft(swatchWidth);
    g.setColour(colour);
    g.fillRect(
        {swatch.x, swatch.center().y - swatchHeight * 0.5f, swatch.w, swatchHeight});

    row.removeFromLeft(swatchGap);
    g.setColour(UI::defaultTheme().get(UI::ThemeKeys::dimText));
    g.drawText(name, row);
    row.removeFromLeft(g.measureText(name) + keyGap);
}
} // namespace

void HistoryGraph::add(const BlockRecord& record)
{
    auto before = BlockRecord {};

    if (!blocks.empty() && blocks.back().record.session == record.session)
        before = blocks.back().record;

    blocks.add({.record = record,
                .hasMissedDeadline = record.missedDeadlines > before.missedDeadlines,
                .hasMissedBlock = record.missedBlocks > before.missedBlocks});

    if (blocks.size() > keptBlocks)
        blocks.erase(blocks.begin());

    repaint();
}

void HistoryGraph::paint(UI::Graphics& g)
{
    auto area = getLocalBounds();
    g.setFontSize(fontSize);

    auto legend = area.removeFromTop(legendRowHeight * 2.f);
    area.removeFromTop(legendRowHeight * 0.25f);
    area.removeFromBottom(legendRowHeight * 0.5f);
    area.removeFromLeft(scaleWidth);

    auto shownBlocks = std::min(blocks.size(), (int) (area.w / blockWidth));
    paintLegend(g, legend, shownBlocks);

    g.setColour(getHostTheme().get(UI::ThemeKeys::panel));
    g.fillRect(area);

    auto plot = area;
    plot.removeFromTop(missLaneHeight);
    paintScale(g, plot);

    auto x = plot.right() - blockWidth * (float) shownBlocks;

    for (auto i = blocks.size() - shownBlocks; i < blocks.size(); ++i)
    {
        paintBlock(g, blocks[i], plot, x);
        x += blockWidth;
    }
}

void HistoryGraph::paintLegend(UI::Graphics& g, UI::Rect area, int shownBlocks) const
{
    constexpr auto barHeight = 10.f;

    auto backendRow = area.removeFromTop(legendRowHeight);
    g.setColour(getHostTheme().get(UI::ThemeKeys::dimText));
    g.drawText(Strings::format("Last {} blocks", shownBlocks),
               backendRow,
               UI::Justification::Right);

    for (const auto& backend: allBackends())
        paintKey(g, backendRow, colourOf(backend.kind), barHeight, backend.name);

    auto markRow = area.removeFromTop(legendRowHeight);
    auto text = getHostTheme().get(UI::ThemeKeys::dimText);
    paintKey(g, markRow, text, barHeight, "In the callback");
    paintKey(g, markRow, text, readyMarkHeight, "Result ready");
    paintKey(g, markRow, deadlineColour, deadlineThickness, "Deadline");
    paintKey(g, markRow, missedDeadlineColour, missMarkHeight, "Missed deadline");
    paintKey(g, markRow, missedBlockColour, missMarkHeight, "Missed worker block");
}

void HistoryGraph::paintScale(UI::Graphics& g, const UI::Rect& plot) const
{
    constexpr auto labelGap = 6.f;

    for (const auto& line: gridlines)
    {
        auto y = yOf(line.milliseconds, plot);
        g.setColour(getHostTheme().get(UI::ThemeKeys::outline));
        g.drawLine({plot.x, y}, {plot.right(), y});

        g.setColour(getHostTheme().get(UI::ThemeKeys::dimText));
        g.drawText(line.label,
                   {plot.x - scaleWidth,
                    y - legendRowHeight * 0.5f,
                    scaleWidth - labelGap,
                    legendRowHeight},
                   UI::Justification::Right);
    }
}

void HistoryGraph::paintBlock(UI::Graphics& g,
                              const Block& block,
                              const UI::Rect& plot,
                              float x) const
{
    const auto& record = block.record;
    auto barHeight = heightOf(record.callbackMs, plot);
    g.setColour(colourOf(record.backend));
    g.fillRect({x, plot.bottom() - barHeight, blockWidth, barHeight});

    if (record.isReadySeen)
    {
        g.setColour(readyColourOf(record.backend));
        g.fillRect({x,
                    yOf(record.readyMs, plot) - readyMarkHeight * 0.5f,
                    blockWidth,
                    readyMarkHeight});
    }

    g.setColour(deadlineColour);
    g.fillRect({x, yOf(record.periodMs, plot), blockWidth, deadlineThickness});

    auto lane = plot.y - missLaneHeight;

    if (block.hasMissedDeadline)
    {
        g.setColour(missedDeadlineColour.withAlpha(0.35f));
        g.fillRect({x, plot.y, blockWidth, plot.h});
        g.setColour(missedDeadlineColour);
        g.fillRect({x, lane, blockWidth, missLaneHeight * 0.5f});
    }

    if (block.hasMissedBlock)
    {
        g.setColour(missedBlockColour);
        g.fillRect(
            {x, lane + missLaneHeight * 0.5f, blockWidth, missLaneHeight * 0.5f});
    }
}
} // namespace ComputeBackendsDemo
