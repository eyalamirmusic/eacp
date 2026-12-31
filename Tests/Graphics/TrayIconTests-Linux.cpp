#include "Common.h"

#include <eacp/Graphics/Tray/StatusNotifierItem-Linux.h>
#include <eacp/Graphics/Tray/TrayMenu-Linux.h>

#include <algorithm>
#include <map>

namespace TrayIconTests
{
using namespace nano;
using namespace eacp::Graphics;

constexpr auto itemInterface = "org.kde.StatusNotifierItem";
constexpr auto itemPath = "/StatusNotifierItem";
constexpr auto propertiesInterface = "org.freedesktop.DBus.Properties";

bool dbusIsAvailable()
{
    return DBus::Library::get() != nullptr;
}

DBus::MessagePtr itemCall(const std::string& interface,
                          const std::string& method,
                          const std::string& path = itemPath)
{
    auto call = DBus::makeCall("org.example.Tray", path, interface, method);
    DBus::Library::get()->messageSetSerial(call.get(), 1);
    return call;
}

DBus::MessagePtr propertyGet(const std::string& interface, const std::string& name)
{
    auto call = itemCall(propertiesInterface, "Get");
    auto writer = DBus::Writer {*call};
    writer.string(interface);
    writer.string(name);
    return call;
}

std::string errorOf(const StatusNotifierItem& item, DBus::Message& call)
{
    auto reply = item.getObject().respondTo(call);
    return reply ? DBus::getErrorName(*reply) : "no reply";
}

struct CountingItem
{
    int activations = 0;
    StatusNotifierItem item {[this] { ++activations; }, "/MenuBar"};
};

auto tArgbOrder = test("TrayIcon/pixmapIsArgbInNetworkOrder") = []
{
    auto image = Image(2, 1, {1, 2, 3, 4, 250, 251, 252, 253});
    auto pixmap = toTrayPixmap(image);

    check(pixmap.width == 2);
    check(pixmap.height == 1);
    check(pixmap.argb
          == eacp::Vector<std::uint8_t> {4, 1, 2, 3, 253, 250, 251, 252});
};

auto tEmptyPixmap = test("TrayIcon/anInvalidImageGivesNoPixmap") = []
{ check(toTrayPixmap({}).argb.empty()); };

auto tLargePixmap = test("TrayIcon/aLargeImageIsHalvedToFit") = []
{
    auto pixmap = toTrayPixmap(Image(1024, 600));

    check(pixmap.width == 256);
    check(pixmap.height == 150);
    check(pixmap.argb.size() == 256 * 150 * 4);
};

auto tHeadless = test("TrayIcon/headlessIsANoOp") = []
{
    auto first = TrayIcon {};
    auto second = TrayIcon {};

    for (auto* tray: {&first, &second})
    {
        tray->setIcon(Image(32, 32));
        tray->setIcon({});
        tray->setTooltip("tooltip");
        tray->setMenu({});
        tray->setOnClick([] {});
        tray->setOnClick({});
        tray->setTemplateRendering(false);
    }
};

auto tIconProperty = test("TrayIcon/iconPixmapPropertyHoldsTheImage") = []
{
    if (!dbusIsAvailable())
        return;

    auto counting = CountingItem {};
    counting.item.setIcon(Image(3, 2));

    auto call = propertyGet(itemInterface, "IconPixmap");
    auto reply = counting.item.getObject().respondTo(*call);

    check(reply != nullptr);
    check(DBus::getSignature(*reply) == "v");

    auto pixmap = DBus::Reader {*reply}.contents().contents().contents();
    check(pixmap.int32() == 3);
    check(pixmap.int32() == 2);
    check(!pixmap.contents().isAtEnd());
    check(pixmap.isAtEnd());
};

auto tTooltipProperty = test("TrayIcon/tooltipIsMadeValidUtf8") = []
{
    if (!dbusIsAvailable())
        return;

    auto counting = CountingItem {};
    counting.item.setTooltip("bad \xff text");

    auto call = propertyGet(itemInterface, "ToolTip");
    auto reply = counting.item.getObject().respondTo(*call);
    auto fields = DBus::Reader {*reply}.contents().contents();

    check(fields.string().empty());
    check(fields.contents().isAtEnd());
    check(fields.string() == "bad \xef\xbf\xbd text");
};

auto tGetAll = test("TrayIcon/getAllListsEveryProperty") = []
{
    if (!dbusIsAvailable())
        return;

    auto counting = CountingItem {};
    auto call = itemCall(propertiesInterface, "GetAll");
    DBus::Writer {*call}.string(itemInterface);

    auto reply = counting.item.getObject().respondTo(*call);
    check(DBus::getSignature(*reply) == "a{sv}");

    auto entries = DBus::Reader {*reply}.contents();
    auto names = eacp::Vector<std::string> {};

    while (!entries.isAtEnd())
        names.add(entries.contents().string());

    check(names.size() == counting.item.getObject().properties.size());
    check(names.contains(std::string {"Id"}));
    check(names.contains(std::string {"IconPixmap"}));
};

auto tActivate = test("TrayIcon/activateRunsTheCallback") = []
{
    if (!dbusIsAvailable())
        return;

    auto counting = CountingItem {};
    auto call = itemCall(itemInterface, "Activate");
    auto writer = DBus::Writer {*call};
    writer.int32(10);
    writer.int32(20);

    check(errorOf(counting.item, *call).empty());
    check(counting.activations == 1);
};

auto tErrors = test("TrayIcon/callsItCannotAnswerGetErrors") = []
{
    if (!dbusIsAvailable())
        return;

    auto counting = CountingItem {};
    auto& item = counting.item;

    auto noArguments = itemCall(itemInterface, "Activate");
    check(errorOf(item, *noArguments) == DBus::Errors::invalidArgs);

    auto noName = itemCall(propertiesInterface, "Get");
    check(errorOf(item, *noName) == DBus::Errors::invalidArgs);

    auto method = itemCall(itemInterface, "Explode");
    check(errorOf(item, *method) == DBus::Errors::unknownMethod);

    auto interface = itemCall("org.example.Other", "Activate");
    check(errorOf(item, *interface) == DBus::Errors::unknownInterface);

    auto property = propertyGet(itemInterface, "Nonsense");
    check(errorOf(item, *property) == DBus::Errors::unknownProperty);

    auto otherInterface = propertyGet("org.example.Other", "Id");
    check(errorOf(item, *otherInterface) == DBus::Errors::unknownInterface);

    auto set = itemCall(propertiesInterface, "Set");
    auto writer = DBus::Writer {*set};
    writer.string(itemInterface);
    writer.string("Id");
    writer.variant("s", [](DBus::Writer& value) { value.string("new"); });
    check(errorOf(item, *set) == DBus::Errors::propertyReadOnly);

    auto otherPath = itemCall(itemInterface, "Activate", "/Elsewhere");
    check(errorOf(item, *otherPath) == "no reply");

    check(counting.activations == 0);
};

auto tIntrospect = test("TrayIcon/introspectionNamesTheInterface") = []
{
    if (!dbusIsAvailable())
        return;

    auto counting = CountingItem {};
    auto call = itemCall("org.freedesktop.DBus.Introspectable", "Introspect");
    auto reply = counting.item.getObject().respondTo(*call);
    auto xml = DBus::Reader {*reply}.string();

    check(xml.find("<interface name=\"org.kde.StatusNotifierItem\">")
          != std::string::npos);
    check(xml.find("<method name=\"Activate\">") != std::string::npos);
    check(xml.find("<signal name=\"NewIcon\">") != std::string::npos);
};

std::string readObjectPathVariant(DBus::Message& reply)
{
    auto* library = DBus::Library::get();
    auto outer = DBus::MessageIterator {};
    auto inner = DBus::MessageIterator {};

    library->iterInit(&reply, &outer);
    library->iterRecurse(&outer, &inner);

    if (library->iterGetArgType(&inner) != 'o')
        return {};

    const char* path = nullptr;
    library->iterGetBasic(&inner, &path);
    return path;
}

auto tMenuProperty = test("TrayIcon/menuPropertyIsAlwaysThere") = []
{
    if (!dbusIsAvailable())
        return;

    auto counting = CountingItem {};
    auto& item = counting.item;

    auto askForMenu = [&]
    {
        auto call = propertyGet(itemInterface, "Menu");
        auto reply = item.getObject().respondTo(*call);
        return readObjectPathVariant(*reply);
    };

    auto clickOpensMenu = [&]
    {
        auto call = propertyGet(itemInterface, "ItemIsMenu");
        auto reply = item.getObject().respondTo(*call);
        return DBus::Reader {*reply}.contents().boolean();
    };

    check(askForMenu() == "/MenuBar");
    check(!clickOpensMenu());

    check(item.setMenuOpensOnLeftClick(true));
    check(!item.setMenuOpensOnLeftClick(true));
    check(askForMenu() == "/MenuBar");
    check(clickOpensMenu());

    check(item.setMenuOpensOnLeftClick(false));
    check(askForMenu() == "/MenuBar");
    check(!clickOpensMenu());
};

constexpr auto menuInterface = "com.canonical.dbusmenu";

struct LayoutNode
{
    int id = 0;
    std::map<std::string, std::string> properties;
    eacp::Vector<LayoutNode> children;
};

std::map<std::string, std::string> readMenuProperties(DBus::Reader reader)
{
    auto properties = std::map<std::string, std::string> {};

    while (!reader.isAtEnd())
    {
        auto entry = reader.contents();
        auto name = entry.string();
        auto value = entry.contents();

        if (name == "enabled")
            properties[name] = value.boolean() ? "true" : "false";
        else if (name == "toggle-state")
            properties[name] = std::to_string(value.int32());
        else
            properties[name] = value.string();
    }

    return properties;
}

LayoutNode readLayoutNode(DBus::Reader fields)
{
    auto node = LayoutNode {};
    node.id = fields.int32();
    node.properties = readMenuProperties(fields.contents());

    auto children = fields.contents();

    while (!children.isAtEnd())
        node.children.add(readLayoutNode(children.contents().contents()));

    return node;
}

void writeIds(DBus::Writer& writer, const eacp::Vector<int>& ids)
{
    writer.array("i",
                 [&](DBus::Writer& elements)
                 {
                     for (auto id: ids)
                         elements.int32(id);
                 });
}

void writeNames(DBus::Writer& writer, const eacp::Vector<std::string>& names)
{
    writer.array("s",
                 [&](DBus::Writer& elements)
                 {
                     for (const auto& name: names)
                         elements.string(name);
                 });
}

eacp::Vector<int> readIds(DBus::Reader reader)
{
    auto ids = eacp::Vector<int> {};

    while (!reader.isAtEnd())
        ids.add(reader.int32());

    return ids;
}

// Asks as a host does. Actions run at once, where the real icon defers them.
struct MenuHost
{
    DBus::MessagePtr call(const std::string& method, const DBus::Writer::Fill& fill)
    {
        auto message = itemCall(menuInterface, method, "/MenuBar");
        auto writer = DBus::Writer {*message};
        fill(writer);
        return menu.getObject().respondTo(*message);
    }

    DBus::MessagePtr getLayout(int parent = 0,
                               int depth = -1,
                               const eacp::Vector<std::string>& names = {})
    {
        return call("GetLayout",
                    [&](DBus::Writer& writer)
                    {
                        writer.int32(parent);
                        writer.int32(depth);
                        writeNames(writer, names);
                    });
    }

    LayoutNode layout(int parent = 0,
                      int depth = -1,
                      const eacp::Vector<std::string>& names = {})
    {
        auto reply = getLayout(parent, depth, names);
        check(DBus::getSignature(*reply) == "u(ia{sv}av)");

        auto reader = DBus::Reader {*reply};
        revision = reader.uint32();
        return readLayoutNode(reader.contents());
    }

    // The error it got, if any.
    std::string sendEvent(int id, const std::string& name = "clicked")
    {
        auto reply = call("Event",
                          [&](DBus::Writer& writer)
                          {
                              writer.int32(id);
                              writer.string(name);
                              writer.variant(
                                  "s", [](DBus::Writer& data) { data.string(""); });
                              writer.uint32(0);
                          });
        return DBus::getErrorName(*reply);
    }

    DBus::MessagePtr clickAll(const eacp::Vector<int>& ids)
    {
        return call("EventGroup",
                    [&](DBus::Writer& writer)
                    {
                        writer.array("(isvu)",
                                     [&](DBus::Writer& events)
                                     {
                                         for (auto id: ids)
                                             events.structure(
                                                 [&](DBus::Writer& event)
                                                 {
                                                     event.int32(id);
                                                     event.string("clicked");
                                                     event.variant(
                                                         "i",
                                                         [](DBus::Writer& data)
                                                         { data.int32(0); });
                                                     event.uint32(0);
                                                 });
                                     });
                    });
    }

    bool aboutToShow(int id = 0)
    {
        auto reply =
            call("AboutToShow", [&](DBus::Writer& writer) { writer.int32(id); });
        return DBus::Reader {*reply}.boolean();
    }

    int countSignals(const std::string& name) const
    {
        return (int) std::count(signals.begin(), signals.end(), name);
    }

    std::uint32_t revision = 0;
    eacp::Vector<std::string> signals;
    eacp::Vector<int> updatedIds;

    TrayMenu menu {[](const MenuAction& action) { action(); },
                   [this](const std::string& name, const DBus::Writer::Fill& fill)
                   { receive(name, fill); }};

private:
    void receive(const std::string& name, const DBus::Writer::Fill& fill)
    {
        signals.add(name);

        auto signal = menu.getObject().makeSignal(name);
        auto writer = DBus::Writer {*signal};
        fill(writer);

        auto isLayout = name == "LayoutUpdated";
        check(DBus::getSignature(*signal) == (isLayout ? "ui" : "a(ia{sv})a(ias)"));

        if (isLayout)
            return;

        updatedIds.clear();
        auto updated = DBus::Reader {*signal}.contents();

        while (!updated.isAtEnd())
            updatedIds.add(updated.contents().int32());
    }
};

auto tMenuLayout = test("TrayIcon/menuLayoutHoldsEveryKindOfItem") = []
{
    if (!dbusIsAvailable())
        return;

    auto nested = Menu {};
    nested.add(MenuItem::withAction("Inner"));

    auto menu = Menu {};
    menu.add(MenuItem::withAction("open_the_file"))
        .add(MenuItem::withCheckableAction(
            "On", [] {}, [] { return true; }))
        .add(MenuItem::withCheckableAction(
            "Off", [] {}, [] { return false; }))
        .addSeparator()
        .add(MenuItem::withAction(
            "Grey", [] {}, {}, [] { return false; }))
        .add(MenuItem::withResponderSelector("Copy", "copy:"))
        .add(MenuItem::withSubmenu("More", nested));

    auto host = MenuHost {};
    check(host.menu.isEmpty());
    host.menu.setMenu(menu);
    check(!host.menu.isEmpty());

    auto root = host.layout();
    check(root.id == 0);
    check(root.properties.at("children-display") == "submenu");
    check(root.children.size() == 6);

    using Properties = std::map<std::string, std::string>;

    check(root.children[0].properties
          == Properties {{"label", "open__the__file"}, {"enabled", "true"}});
    check(root.children[1].properties
          == Properties {{"label", "On"},
                         {"enabled", "true"},
                         {"toggle-type", "checkmark"},
                         {"toggle-state", "1"}});
    check(root.children[2].properties.at("toggle-state") == "0");
    check(root.children[3].properties == Properties {{"type", "separator"}});
    check(root.children[4].properties.at("enabled") == "false");

    auto& more = root.children[5];
    check(more.properties.at("children-display") == "submenu");
    check(more.children.size() == 1);
    check(more.children[0].properties.at("label") == "Inner");
};

auto tMenuLayoutArguments = test("TrayIcon/menuLayoutHonoursItsArguments") = []
{
    if (!dbusIsAvailable())
        return;

    auto nested = Menu {};
    nested.add(MenuItem::withAction("Inner"));

    auto host = MenuHost {};
    host.menu.setMenu(Menu {}.add(MenuItem::withSubmenu("More", nested)));

    check(host.layout(0, 0).children.empty());

    auto oneLevel = host.layout(0, 1);
    check(oneLevel.children.size() == 1);
    check(oneLevel.children[0].children.empty());

    auto moreId = oneLevel.children[0].id;
    auto more = host.layout(moreId, -1, {"label"});
    check(more.id == moreId);
    check(more.properties.size() == 1);
    check(more.properties.at("label") == "More");
    check(more.children[0].properties.size() == 1);

    check(DBus::getErrorName(*host.getLayout(999)) == DBus::Errors::invalidArgs);
};

auto tMenuProperties = test("TrayIcon/menuPropertiesCanBeAskedFor") = []
{
    if (!dbusIsAvailable())
        return;

    auto host = MenuHost {};
    host.menu.setMenu(Menu {}
                          .add(MenuItem::withAction("First"))
                          .add(MenuItem::withAction("Second")));

    auto second = host.layout().children[1].id;

    auto askGroup = [&](const eacp::Vector<int>& ids)
    {
        return host.call("GetGroupProperties",
                         [&](DBus::Writer& writer)
                         {
                             writeIds(writer, ids);
                             writeNames(writer, {"label"});
                         });
    };

    auto reply = askGroup({second, 999});
    check(DBus::getSignature(*reply) == "a(ia{sv})");

    auto elements = DBus::Reader {*reply}.contents();
    auto element = elements.contents();
    check(element.int32() == second);
    check(readMenuProperties(element.contents()).at("label") == "Second");
    check(elements.isAtEnd());

    auto everything = askGroup({});
    auto all = DBus::Reader {*everything}.contents();
    auto count = 0;

    for (; !all.isAtEnd(); all.contents())
        ++count;

    check(count == 3);

    auto askOne = [&](int id, const std::string& name)
    {
        return host.call("GetProperty",
                         [&](DBus::Writer& writer)
                         {
                             writer.int32(id);
                             writer.string(name);
                         });
    };

    auto label = askOne(second, "label");
    check(DBus::Reader {*label}.contents().string() == "Second");
    check(DBus::getErrorName(*askOne(second, "nonsense"))
          == DBus::Errors::invalidArgs);
    check(DBus::getErrorName(*askOne(999, "label")) == DBus::Errors::invalidArgs);
};

auto tMenuState = test("TrayIcon/menuStateIsAskedForWhenAboutToShow") = []
{
    if (!dbusIsAvailable())
        return;

    auto isOn = false;
    auto isAvailable = true;

    auto nested = Menu {};
    nested.add(
        MenuItem::withAction("Inner", [] {}, {}, [&] { return isAvailable; }));

    auto host = MenuHost {};
    host.menu.setMenu(Menu {}
                          .add(MenuItem::withCheckableAction(
                              "On", [] {}, [&] { return isOn; }))
                          .add(MenuItem::withSubmenu("More", nested)));

    auto before = host.layout();
    auto checkable = before.children[0].id;
    auto inner = before.children[1].children[0].id;
    check(!host.aboutToShow());

    isOn = true;
    isAvailable = false;
    check(host.aboutToShow());
    check(host.countSignals("ItemsPropertiesUpdated") == 1);
    check(host.updatedIds == eacp::Vector<int> {checkable, inner});
    check(!host.aboutToShow());

    isAvailable = true;
    auto after = host.layout();
    check(after.children[0].properties.at("toggle-state") == "1");
    check(after.children[1].children[0].properties.at("enabled") == "true");
    check(host.countSignals("ItemsPropertiesUpdated") == 2);

    isOn = false;
    auto reply =
        host.call("AboutToShowGroup",
                  [&](DBus::Writer& writer) { writeIds(writer, {0, 999}); });
    auto reader = DBus::Reader {*reply};
    check(readIds(reader.contents()) == eacp::Vector<int> {0});
    check(readIds(reader.contents()) == eacp::Vector<int> {999});
};

auto tMenuEvents = test("TrayIcon/menuClicksRunOnlyEnabledItems") = []
{
    if (!dbusIsAvailable())
        return;

    auto runs = 0;
    auto isAvailable = false;
    auto count = [&] { ++runs; };

    auto host = MenuHost {};
    host.menu.setMenu(Menu {}
                          .add(MenuItem::withAction("Run", count))
                          .add(MenuItem::withAction(
                              "Grey", count, {}, [&] { return isAvailable; }))
                          .addSeparator());

    auto root = host.layout();
    auto run = root.children[0].id;
    auto grey = root.children[1].id;

    check(host.sendEvent(run).empty());
    check(runs == 1);

    check(host.sendEvent(run, "hovered").empty());
    check(host.sendEvent(0).empty());
    check(host.sendEvent(root.children[2].id).empty());
    check(host.sendEvent(grey).empty());
    check(runs == 1);

    isAvailable = true;
    check(host.sendEvent(grey).empty());
    check(runs == 2);

    auto reply = host.clickAll({run, 999});
    check(readIds(DBus::Reader {*reply}.contents()) == eacp::Vector<int> {999});
    check(runs == 3);

    check(DBus::getErrorName(*host.clickAll({998, 999}))
          == DBus::Errors::invalidArgs);
};

auto tMenuReplaced = test("TrayIcon/aReplacedMenusIdsAreNeverUsedAgain") = []
{
    if (!dbusIsAvailable())
        return;

    auto runs = 0;
    auto menu = Menu {}.add(MenuItem::withAction("Run", [&] { ++runs; }));

    auto host = MenuHost {};
    host.menu.setMenu(menu);
    auto oldId = host.layout().children[0].id;
    auto oldRevision = host.revision;

    host.menu.setMenu(menu);
    check(host.layout().children[0].id != oldId);
    check(host.revision > oldRevision);
    check(host.countSignals("LayoutUpdated") == 2);

    check(host.sendEvent(oldId) == DBus::Errors::invalidArgs);
    check(runs == 0);

    host.menu.setMenu({});
    check(host.menu.isEmpty());
    check(host.layout().children.empty());
};

// Its menu replaces itself, once each time it is armed, from the predicates a
// host's calls ask.
struct SelfReplacingMenu
{
    SelfReplacingMenu() { host.menu.setMenu(makeMenu("Old")); }

    Menu makeMenu(const std::string& title)
    {
        auto replaceAndAllow = [this]
        {
            if (std::exchange(isArmed, false))
                host.menu.setMenu(makeMenu("New"));

            return true;
        };

        auto nested = Menu {};
        nested.add(MenuItem::withCheckableAction(
            "Inner", [this] { ++runs; }, replaceAndAllow));

        return Menu {}
            .add(MenuItem::withAction(
                title, [this] { ++runs; }, {}, replaceAndAllow))
            .add(MenuItem::withSubmenu("More", nested));
    }

    bool isArmed = false;
    int runs = 0;
    MenuHost host;
};

auto tMenuReplacesItself = test("TrayIcon/aMenuMayBeReplacedByItsPredicates") = []
{
    if (!dbusIsAvailable())
        return;

    auto replacing = SelfReplacingMenu {};
    auto& host = replacing.host;
    auto old = host.layout().children[0].id;

    replacing.isArmed = true;
    auto root = host.layout();
    check(!replacing.isArmed);
    check(root.children.size() == 2);
    check(root.children[0].id != old);
    check(root.children[0].properties.at("label") == "New");

    replacing.isArmed = true;
    check(host.aboutToShow());

    auto more = host.layout().children[1].id;
    replacing.isArmed = true;
    check(DBus::getErrorName(*host.getLayout(more)) == DBus::Errors::invalidArgs);

    auto first = host.layout().children[0].id;
    replacing.isArmed = true;
    auto label = host.call("GetProperty",
                           [&](DBus::Writer& writer)
                           {
                               writer.int32(first);
                               writer.string("label");
                           });
    check(DBus::getErrorName(*label) == DBus::Errors::invalidArgs);

    auto clicked = host.layout().children[0].id;
    replacing.isArmed = true;
    check(host.sendEvent(clicked).empty());
    check(!replacing.isArmed);
    check(replacing.runs == 1);
    check(host.sendEvent(clicked) == DBus::Errors::invalidArgs);
};
} // namespace TrayIconTests
