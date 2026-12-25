#pragma once

#include "../Common.h"

#include <functional>

namespace eacp::Graphics
{
struct SystemTextFont
{
    bool operator==(const SystemTextFont&) const = default;

    float pointSize = 17.f;

    // 100 to 900, as in CSS, without the user's Bold Text setting.
    int weight = 400;
};

// The iOS text styles, by default at the default text size.
struct SystemTextFonts
{
    bool operator==(const SystemTextFonts&) const = default;

    SystemTextFont largeTitle {34.f};
    SystemTextFont title1 {28.f};
    SystemTextFont title2 {22.f};
    SystemTextFont title3 {20.f};
    SystemTextFont headline {17.f, 600};
    SystemTextFont body {17.f};
    SystemTextFont callout {16.f};
    SystemTextFont subheadline {15.f};
    SystemTextFont footnote {13.f};
    SystemTextFont caption1 {12.f};
    SystemTextFont caption2 {11.f};
};

// At the live text size on iOS, main thread only; the defaults elsewhere.
SystemTextFonts getSystemTextFonts();

// Calls back when getSystemTextFonts() changes, with its new value; a change
// made in the background arrives on return. Main thread only, the callback
// included, which must not destroy the observer. Never calls back off iOS.
class SystemTextSizeObserver
{
public:
    using ChangeCallback = std::function<void(const SystemTextFonts& fonts)>;

    explicit SystemTextSizeObserver(const ChangeCallback& onChange);

private:
    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::Graphics
