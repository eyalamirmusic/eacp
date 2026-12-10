#include "SlidingBox.h"

namespace eacp::Gallery
{
void SlidingBox::paint(UI::Graphics& g)
{
    constexpr auto boxSize = 40.f;
    auto area = getLocalBounds();

    g.fillAll({0.1f, 0.1f, 0.12f, 1.f});

    auto x = (float) phase * (area.w - boxSize);

    g.setColour({0.95f, 0.3f, 0.2f, 1.f});
    g.fillRect({x, area.h / 2.f - boxSize / 2.f, boxSize, boxSize});
}
} // namespace eacp::Gallery
