#pragma once

#include "../DBus/DBusObject-Linux.h"
#include "../Image/Image.h"

namespace eacp::Graphics
{
// An image as StatusNotifierItem sends one: 32 bits a pixel, bytes A, R, G, B.
struct TrayPixmap
{
    int width = 0;
    int height = 0;
    Vector<std::uint8_t> argb;
};

// Halved until neither side is over 256 pixels, far above any panel's size,
// because a panel fetches the whole pixmap over the bus on every change. Empty
// for an image holding nothing.
TrayPixmap toTrayPixmap(const Image& image);

// The org.kde.StatusNotifierItem object a tray host reads an icon from. It
// answers messages and holds no connection, so a test can ask it directly.
class StatusNotifierItem
{
public:
    // The menu's object is always named, even with nothing in it: some hosts
    // show no icon without one, or miss one named later.
    StatusNotifierItem(Callback onActivateToUse, std::string menuPathToUse);

    StatusNotifierItem(const StatusNotifierItem&) = delete;
    StatusNotifierItem& operator=(const StatusNotifierItem&) = delete;

    void setIcon(const Image& icon) { pixmap = toTrayPixmap(icon); }
    void setTooltip(const std::string& text) { tooltip = text; }

    // Instead of activating the icon. Returns whether that changed.
    bool setMenuOpensOnLeftClick(bool shouldOpen);

    const DBus::Object& getObject() const { return object; }

private:
    DBus::Object makeObject();

    Callback onActivate = [] {};
    std::string menuPath;
    TrayPixmap pixmap;
    std::string tooltip;
    bool menuOpensOnLeftClick = false;
    DBus::Object object;
};
} // namespace eacp::Graphics
