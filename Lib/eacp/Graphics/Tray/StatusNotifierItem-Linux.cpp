#include "StatusNotifierItem-Linux.h"

#include "../Image/ImageOps.h"

#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Utils/Files.h>

#include <algorithm>

namespace eacp::Graphics
{
namespace
{
constexpr auto maxTrayPixmapSide = 256;
constexpr auto pixmapsSignature = "a(iiay)";

// Never empty: hosts keep their settings for an icon under it.
std::string trayAppName()
{
    if (auto name = Platform::getAppName(); !name.empty())
        return std::string {name};

    auto executable = Files::executablePath().fileName();
    return executable.empty() ? "eacp" : executable;
}

Image fittedForTray(Image image)
{
    while (std::max(image.width(), image.height()) > maxTrayPixmapSide)
        image = resizeBilinear(
            image, std::max(1, image.width() / 2), std::max(1, image.height() / 2));

    return image;
}

void writeTrayPixmaps(DBus::Writer& writer, const TrayPixmap& pixmap)
{
    writer.array("(iiay)",
                 [&](DBus::Writer& pixmaps)
                 {
                     if (pixmap.argb.empty())
                         return;

                     pixmaps.structure(
                         [&](DBus::Writer& entry)
                         {
                             entry.int32(pixmap.width);
                             entry.int32(pixmap.height);
                             entry.bytes(pixmap.argb);
                         });
                 });
}
} // namespace

TrayPixmap toTrayPixmap(const Image& image)
{
    if (!image.isValid())
        return {};

    auto fitted = fittedForTray(image);
    const auto& rgba = fitted.pixels();

    auto pixmap = TrayPixmap {fitted.width(), fitted.height(), {}};
    pixmap.argb.resize(rgba.size());

    for (auto i = 0; i + 3 < rgba.size(); i += 4)
    {
        pixmap.argb[i] = rgba[i + 3];
        pixmap.argb[i + 1] = rgba[i];
        pixmap.argb[i + 2] = rgba[i + 1];
        pixmap.argb[i + 3] = rgba[i + 2];
    }

    return pixmap;
}

StatusNotifierItem::StatusNotifierItem(Callback onActivateToUse,
                                       std::string menuPathToUse)
    : onActivate(std::move(onActivateToUse))
    , menuPath(std::move(menuPathToUse))
    , object(makeObject())
{
}

bool StatusNotifierItem::setMenuOpensOnLeftClick(bool shouldOpen)
{
    return std::exchange(menuOpensOnLeftClick, shouldOpen) != shouldOpen;
}

DBus::Object StatusNotifierItem::makeObject()
{
    auto appName = trayAppName();

    auto item = DBus::Object {};
    item.path = "/StatusNotifierItem";
    item.interface = "org.kde.StatusNotifierItem";

    item.properties.add(DBus::textProperty("Category", "ApplicationStatus"));
    item.properties.add(DBus::textProperty("Id", appName));
    item.properties.add(DBus::textProperty("Title", appName));
    item.properties.add(DBus::textProperty("Status", "Active"));
    item.properties.add(
        {"WindowId", "i", [](DBus::Writer& writer) { writer.int32(0); }});
    item.properties.add(DBus::textProperty("IconName", ""));
    item.properties.add({"IconPixmap",
                         pixmapsSignature,
                         [this](DBus::Writer& writer)
                         { writeTrayPixmaps(writer, pixmap); }});
    item.properties.add({"ToolTip",
                         "(sa(iiay)ss)",
                         [this](DBus::Writer& writer)
                         {
                             writer.structure(
                                 [this](DBus::Writer& fields)
                                 {
                                     fields.string("");
                                     writeTrayPixmaps(fields, {});
                                     fields.string(tooltip);
                                     fields.string("");
                                 });
                         }});
    item.properties.add({"Menu",
                         "o",
                         [this](DBus::Writer& writer)
                         { writer.objectPath(menuPath); }});
    item.properties.add({"ItemIsMenu",
                         "b",
                         [this](DBus::Writer& writer)
                         { writer.boolean(menuOpensOnLeftClick); }});

    item.methods.add({"Activate",
                      {"i", "i"},
                      {},
                      [this](DBus::Message& call)
                      {
                          onActivate();
                          return DBus::makeReply(call);
                      }});

    item.signals.add({"NewIcon", {}});
    item.signals.add({"NewMenu", {}});
    item.signals.add({"NewToolTip", {}});

    return item;
}
} // namespace eacp::Graphics
