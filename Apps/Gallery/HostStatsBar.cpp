#include "HostStatsBar.h"

namespace eacp::Gallery
{
void HostStatsBar::paint(UI::Graphics& g)
{
    auto* owner = getHost();

    if (owner == nullptr)
        return;

    auto text = describe(*owner);
    auto colour = highlight(*owner) ? UI::ThemeKeys::text : UI::ThemeKeys::dimText;

    g.setColour(getHostTheme().get(colour));
    g.drawText(text, getLocalBounds(), justification);

    if (text == lastPainted)
        return;

    lastPainted = text;

    if (logChanges)
        LOG(text);

    scope.call([this] { repaint(); });
}
} // namespace eacp::Gallery
