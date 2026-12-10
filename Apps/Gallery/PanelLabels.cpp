#include "PanelLabels.h"

#include <algorithm>

namespace eacp::Gallery
{
PanelLabels::PanelLabels(Vector<PanelLabel> labelsToUse,
                         PanelLabelAlignment alignmentToUse)
    : labels(std::move(labelsToUse))
    , alignment(alignmentToUse)
{
}

void PanelLabels::paint(Graphics::Context& g)
{
    constexpr auto nameHalfCharWidth = 4.5f;
    constexpr auto noteHalfCharWidth = 3.3f;
    constexpr auto topBaselineY = 24.f;
    constexpr auto noteLineHeight = 22.f;
    constexpr auto centredMargin = 8.f;
    constexpr auto leftInset = 18.f;

    auto bounds = getLocalBounds();
    auto panelWidth = bounds.w / (float) labels.size();
    auto bottomBaselineY = bounds.h - 18.f;

    g.setColor(Graphics::Color::white());

    for (auto i = 0; i < labels.size(); ++i)
    {
        auto& label = labels[i];
        auto panelX = panelWidth * (float) i;

        auto startX = [&](const std::string& text, float halfCharWidth)
        {
            if (alignment == PanelLabelAlignment::Left)
                return panelX + leftInset;

            auto centreX = panelX + panelWidth * 0.5f;
            auto width = (float) text.size() * halfCharWidth * 2.f;
            return std::max(panelX + centredMargin, centreX - width * 0.5f);
        };

        auto drawNote = [&](const std::string& note, float baselineY)
        {
            if (!note.empty())
                g.drawText(
                    note, {startX(note, noteHalfCharWidth), baselineY}, noteFont);
        };

        g.drawText(label.name,
                   {startX(label.name, nameHalfCharWidth), topBaselineY},
                   nameFont);

        if (label.secondNote.empty())
            drawNote(label.note, bottomBaselineY);
        else
        {
            drawNote(label.note, bottomBaselineY - noteLineHeight);
            drawNote(label.secondNote, bottomBaselineY);
        }
    }
}
} // namespace eacp::Gallery
