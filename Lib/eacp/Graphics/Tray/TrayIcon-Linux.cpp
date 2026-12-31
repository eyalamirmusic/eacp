#include "TrayIcon.h"

#include "StatusNotifierItem-Linux.h"
#include "TrayMenu-Linux.h"
#include "../DBus/SessionBus-Linux.h"

#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Core/Threads/EventLoop.h>

namespace eacp::Graphics
{
namespace
{
constexpr auto trayWatcherName = "org.kde.StatusNotifierWatcher";
constexpr auto trayWatcherPath = "/StatusNotifierWatcher";
constexpr auto busDaemonName = "org.freedesktop.DBus";

const auto trayWatcherOwnerRule =
    std::string {"type='signal',sender='org.freedesktop.DBus',"
                 "interface='org.freedesktop.DBus',member='NameOwnerChanged',"
                 "arg0='org.kde.StatusNotifierWatcher'"};

bool isNewTrayWatcher(DBus::Message& message)
{
    if (!DBus::isSignal(message) || DBus::getSender(message) != busDaemonName
        || DBus::getMember(message) != "NameOwnerChanged")
        return false;

    auto reader = DBus::Reader {message};
    auto name = reader.string();
    auto previousOwner = reader.string();
    auto newOwner = reader.string();

    return name == trayWatcherName && !newOwner.empty();
}
} // namespace

// Each icon has a connection of its own, since a host tells items apart by bus
// name and expects each at the same path. Closing it is what removes the icon.
struct TrayIcon::Native : std::enable_shared_from_this<Native>
{
    Native()
    {
        if (Apps::getAppEnvironment().headless)
            return;

        if (!bus.connect([this](DBus::Message& message) { return handle(message); }))
            return;

        bus.addMatch(trayWatcherOwnerRule);
        registerWithWatcher();
    }

    void registerWithWatcher()
    {
        auto call = DBus::makeCall(trayWatcherName,
                                   trayWatcherPath,
                                   trayWatcherName,
                                   "RegisterStatusNotifierItem");
        DBus::Writer {*call}.string(bus.getUniqueName());

        DBus::Library::get()->messageSetNoReply(call.get(), 1);
        DBus::Library::get()->messageSetAutoStart(call.get(), 0);

        bus.send(*call);
    }

    bool handle(DBus::Message& message)
    {
        if (isNewTrayWatcher(message))
        {
            registerWithWatcher();
            return true;
        }

        if (!DBus::isMethodCall(message))
            return false;

        auto reply = item.getObject().respondTo(message);

        if (!reply)
            reply = menu.getObject().respondTo(message);

        if (!reply)
            return false;

        if (DBus::Library::get()->messageGetNoReply(&message) == 0)
            bus.send(*reply);

        return true;
    }

    void setIcon(const Image& icon)
    {
        item.setIcon(icon);
        emit(item.getObject(), "NewIcon");
    }

    void setTooltip(const std::string& text)
    {
        item.setTooltip(text);
        emit(item.getObject(), "NewToolTip");
    }

    void setMenu(const Menu& newMenu)
    {
        menu.setMenu(newMenu);
        updateMenuOfItem();
    }

    void setOnClick(Callback callback)
    {
        hasOnClick = callback != nullptr;
        onClick = hasOnClick ? std::move(callback) : [] {};
        updateMenuOfItem();
    }

    void updateMenuOfItem()
    {
        if (item.setMenuOpensOnLeftClick(!menu.isEmpty() && !hasOnClick))
            emit(item.getObject(), "NewMenu");
    }

    void emit(
        const DBus::Object& object,
        const std::string& signal,
        const DBus::Writer::Fill& arguments = [](DBus::Writer&) {})
    {
        if (!bus.isConnected())
            return;

        auto message = object.makeSignal(signal);
        auto writer = DBus::Writer {*message};
        arguments(writer);
        bus.send(*message);
    }

    // Deferred with a copy of its own, so that the action may replace the menu
    // or destroy the TrayIcon.
    void runMenuAction(const MenuAction& action)
    {
        Threads::callAsync(
            [weak = weak_from_this(), action]
            {
                if (!weak.expired() && action)
                    action();
            });
    }

    // Deferred so that the callback may destroy the TrayIcon, and looked up
    // when it runs so that one destroyed meanwhile is not called.
    void clicked()
    {
        Threads::callAsync(
            [weak = weak_from_this()]
            {
                auto callback = Callback {[] {}};

                if (auto self = weak.lock())
                    callback = self->onClick;

                callback();
            });
    }

    Callback onClick = [] {};
    bool hasOnClick = false;
    TrayMenu menu {
        [this](const MenuAction& action) { runMenuAction(action); },
        [this](const std::string& signal, const DBus::Writer::Fill& arguments)
        { emit(menu.getObject(), signal, arguments); }};
    StatusNotifierItem item {[this] { clicked(); }, menu.getObject().path};
    DBus::SessionBus bus;
};

TrayIcon::TrayIcon() = default;
TrayIcon::~TrayIcon() = default;

void TrayIcon::setIcon(const Image& icon)
{
    impl->setIcon(icon);
}

void TrayIcon::setTooltip(const std::string& text)
{
    impl->setTooltip(text);
}

void TrayIcon::setMenu(const Menu& menu)
{
    impl->setMenu(menu);
}

void TrayIcon::setOnClick(Callback callback)
{
    impl->setOnClick(std::move(callback));
}

void TrayIcon::setTemplateRendering(bool) {}
} // namespace eacp::Graphics
