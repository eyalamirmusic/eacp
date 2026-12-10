#pragma once

#include "HostStatsBar.h"

#include <string>
#include <utility>

namespace eacp::Gallery
{
// A demo's window: a title along the top, a HostStatsBar along the bottom and
// `content`, built from the arguments after the title, filling the rest. Set
// `stats.describe` for the footer's line.
template <typename Content>
struct DemoPage : UI::Component
{
    template <typename... ContentArgs>
    explicit DemoPage(std::string titleText, ContentArgs&&... contentArgs)
        : title(std::move(titleText))
        , content(std::forward<ContentArgs>(contentArgs)...)
    {
        title.setThemeColour(UI::ThemeKeys::text);
        addChildren({title, content, stats});
    }

    void resized() override
    {
        auto area = getLocalBounds().inset(padding);

        title.setBounds(area.removeFromTop(28.f));
        area.removeFromTop(padding);

        stats.setBounds(area.removeFromBottom(22.f));
        area.removeFromBottom(6.f);

        content.setBounds(area);
    }

    float padding = 12.f;

    UI::Label title;
    Content content;
    HostStatsBar stats;
};
} // namespace eacp::Gallery
