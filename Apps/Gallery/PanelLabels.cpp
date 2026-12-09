#include "PanelLabels.h"

namespace eacp::Gallery
{
PanelLabels::PanelLabels(Vector<PanelLabel> labelsToUse)
    : labels(std::move(labelsToUse))
{
}

void PanelLabels::paint(Graphics::Context& g)
{
    constexpr auto nameHalfCharWidth = 4.5f;
    constexpr auto noteHalfCharWidth = 3.3f;
    constexpr auto topBaselineY = 24.f;

    auto bounds = getLocalBounds();
    auto panelWidth = bounds.w / (float) labels.size();
    auto bottomBaselineY = bounds.h - 18.f;

    g.setColor(Graphics::Color::white());

    for (auto i = 0; i < labels.size(); ++i)
    {
        auto& label = labels[i];
        auto centreX = panelWidth * ((float) i + 0.5f);
        auto nameWidth = (float) label.name.size() * nameHalfCharWidth * 2.f;
        auto noteWidth = (float) label.note.size() * noteHalfCharWidth * 2.f;

        g.drawText(label.name, {centreX - nameWidth * 0.5f, topBaselineY}, nameFont);
        g.drawText(
            label.note, {centreX - noteWidth * 0.5f, bottomBaselineY}, noteFont);
    }
}
} // namespace eacp::Gallery
