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

    auto self = UI::SafePointer<HostStatsBar> {this};

    Threads::callAsync(
        [self]
        {
            if (self != nullptr)
                self->repaint();
        });
}
} // namespace eacp::Gallery
