#pragma once

#include "../DBus/DBusObject-Linux.h"
#include "../Image/Image.h"

namespace eacp::Graphics
{
// Four bytes a pixel, in the order A, R, G, B.
struct TrayPixmap
{
    int width = 0;
    int height = 0;
    Vector<std::uint8_t> argb;
};

// Halved until neither side is over 256 pixels. Empty for an invalid image.
TrayPixmap toTrayPixmap(const Image& image);

// The org.kde.StatusNotifierItem object a tray host reads an icon from.
class StatusNotifierItem
{
public:
    // `onActivate` is called from inside a D-Bus handler: defer application code.
    StatusNotifierItem(Callback onActivateToUse, std::string menuPathToUse);

    StatusNotifierItem(const StatusNotifierItem&) = delete;
    StatusNotifierItem& operator=(const StatusNotifierItem&) = delete;

    void setIcon(const Image& icon) { pixmap = toTrayPixmap(icon); }
    void setTooltip(const std::string& text) { tooltip = text; }

    // Returns whether that changed.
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
