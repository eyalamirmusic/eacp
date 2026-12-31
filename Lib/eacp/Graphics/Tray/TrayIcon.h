#pragma once

#include "../Image/Image.h"
#include "../Menu/Menu.h"

namespace eacp::Graphics
{

// Shown for as long as it lives. Callbacks fire on the main thread.
// GNOME shows it only with an AppIndicator extension.
class TrayIcon
{
public:
    TrayIcon();
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    // Square RGBA, 32x32 or larger. Call setTemplateRendering() first.
    void setIcon(const Image& icon);

    void setTooltip(const std::string& text);

    // Opens on click on macOS, on right-click on Windows and Linux, where on
    // Linux a left-click opens it too while no setOnClick callback is set.
    // An item's isEnabled and isChecked must not destroy the TrayIcon.
    void setMenu(const Menu& menu);

    // Left-click; on macOS only while no menu is set.
    void setOnClick(Callback callback);

    // macOS only, default true: tinted from the alpha channel.
    void setTemplateRendering(bool shouldRenderAsTemplate);

private:
    struct Native;
    Pimpl<Native> impl;
};

} // namespace eacp::Graphics
