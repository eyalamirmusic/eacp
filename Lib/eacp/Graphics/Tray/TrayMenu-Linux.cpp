#include "TrayMenu-Linux.h"

namespace eacp::Graphics
{
namespace
{
constexpr auto trayMenuRootId = 0;
constexpr auto trayMenuProtocolVersion = 3u;

// A single underscore marks the access key.
std::string escapedMenuLabel(const std::string& title)
{
    auto label = std::string {};

    for (auto character: title)
        label.append(character == '_' ? 2 : 1, character);

    return label;
}

Vector<std::int32_t> readMenuIds(DBus::Reader& reader)
{
    auto ids = Vector<std::int32_t> {};
    auto elements = reader.contents();

    while (!elements.isAtEnd())
        ids.add(elements.int32());

    return ids;
}

Vector<std::string> readMenuPropertyNames(DBus::Reader& reader)
{
    auto names = Vector<std::string> {};
    auto elements = reader.contents();

    while (!elements.isAtEnd())
        names.add(elements.string());

    return names;
}

void writeMenuIds(DBus::Writer& writer, const Vector<std::int32_t>& ids)
{
    writer.array("i",
                 [&](DBus::Writer& elements)
                 {
                     for (auto id: ids)
                         elements.int32(id);
                 });
}

void writeMenuItemProperties(DBus::Writer& writer,
                             int id,
                             const Vector<DBus::Property>& properties)
{
    writer.structure(
        [&](DBus::Writer& fields)
        {
            fields.int32(id);
            DBus::writeProperties(fields, properties);
        });
}

DBus::MessagePtr unknownMenuItemError(DBus::Message& call)
{
    return DBus::makeError(call, DBus::Errors::invalidArgs, "No such menu item");
}
} // namespace

TrayMenu::State TrayMenu::Item::askForState() const
{
    if (kind == MenuEntryKind::Separator || id == trayMenuRootId)
        return {};

    return {source.isEnabled(), source.isChecked && source.isChecked()};
}

TrayMenu::TrayMenu(RunAction runActionToUse, EmitSignal emitSignalToUse)
    : runAction(std::move(runActionToUse))
    , emitSignal(std::move(emitSignalToUse))
    , object(makeObject())
{
    clear();
}

void TrayMenu::clear()
{
    items.clear();
    items.add(Item {});
}

void TrayMenu::setMenu(const Menu& menu)
{
    clear();

    auto visible = visibleMenuBar(MenuBar {}.add(menu));

    for (const auto& root: visible.menus)
        addItems(root, trayMenuRootId);

    ++revision;

    emitSignal("LayoutUpdated",
               [this](DBus::Writer& writer)
               {
                   writer.uint32(revision);
                   writer.int32(trayMenuRootId);
               });
}

void TrayMenu::addItems(const Menu& menu, int parentId)
{
    for (const auto& source: menu.items)
    {
        auto id = nextId++;
        auto kind = classifyMenuEntry(source);
        items.add(Item {id, parentId, kind, source, {}});

        if (kind == MenuEntryKind::Submenu)
            addItems(*source.submenu, id);
    }
}

const TrayMenu::Item* TrayMenu::findItem(int id) const
{
    for (const auto& item: items)
        if (item.id == id)
            return &item;

    return nullptr;
}

bool TrayMenu::refresh()
{
    auto asked = items;
    auto askedRevision = revision;
    auto changed = Vector<const Item*> {};

    for (auto i = 0; i < asked.size(); ++i)
    {
        auto state = asked[i].askForState();
        auto menuWasReplaced = revision != askedRevision;

        if (menuWasReplaced)
            return true;

        if (state == items[i].state)
            continue;

        items[i].state = state;
        changed.add(&items[i]);
    }

    if (changed.empty())
        return false;

    emitSignal("ItemsPropertiesUpdated",
               [&](DBus::Writer& writer)
               {
                   writer.array("(ia{sv})",
                                [&](DBus::Writer& updated)
                                {
                                    for (const auto* item: changed)
                                        writeMenuItemProperties(
                                            updated,
                                            item->id,
                                            getProperties(
                                                *item, {"enabled", "toggle-state"}));
                                });
                   writer.array("(ias)", [](DBus::Writer&) {});
               });

    return true;
}

// The state is always spelled out, even where it is the protocol's default: a
// host updating an item it knows leaves alone whatever is not mentioned.
Vector<DBus::Property> TrayMenu::getProperties(const Item& item, const Names& names)
{
    auto properties = Vector<DBus::Property> {};

    if (item.kind == MenuEntryKind::Separator)
        properties.add(DBus::textProperty("type", "separator"));

    if (item.kind == MenuEntryKind::Submenu)
        properties.add(DBus::textProperty("children-display", "submenu"));

    if (item.kind != MenuEntryKind::Separator && item.id != trayMenuRootId)
    {
        properties.add(
            DBus::textProperty("label", escapedMenuLabel(item.source.title)));
        properties.add({"enabled",
                        "b",
                        [enabled = item.state.isEnabled](DBus::Writer& writer)
                        { writer.boolean(enabled); }});
    }

    if (item.kind == MenuEntryKind::Command && item.source.isChecked)
    {
        properties.add(DBus::textProperty("toggle-type", "checkmark"));
        properties.add({"toggle-state",
                        "i",
                        [checked = item.state.isChecked](DBus::Writer& writer)
                        { writer.int32(checked ? 1 : 0); }});
    }

    if (!names.empty())
        properties.eraseIf([&](const DBus::Property& property)
                           { return !names.contains(property.name); });

    return properties;
}

void TrayMenu::writeLayout(DBus::Writer& writer,
                           const Item& item,
                           int depth,
                           const Names& names) const
{
    auto writeChildren = [&](DBus::Writer& children)
    {
        if (depth == 0)
            return;

        // Any negative depth means all of them.
        auto childDepth = depth > 0 ? depth - 1 : depth;

        for (const auto& child: items)
            if (child.parentId == item.id && child.id != trayMenuRootId)
                children.variant("(ia{sv}av)",
                                 [&](DBus::Writer& value)
                                 { writeLayout(value, child, childDepth, names); });
    };

    writer.structure(
        [&](DBus::Writer& fields)
        {
            fields.int32(item.id);
            DBus::writeProperties(fields, getProperties(item, names));
            fields.array("v", writeChildren);
        });
}

DBus::MessagePtr TrayMenu::getLayout(DBus::Message& call)
{
    auto reader = DBus::Reader {call};
    auto parentId = reader.int32();
    auto depth = reader.int32();
    auto names = readMenuPropertyNames(reader);

    refresh();

    auto* parent = findItem(parentId);

    if (parent == nullptr)
        return unknownMenuItemError(call);

    auto reply = DBus::makeReply(call);
    auto writer = DBus::Writer {*reply};
    writer.uint32(revision);
    writeLayout(writer, *parent, depth, names);
    return reply;
}

DBus::MessagePtr TrayMenu::getGroupProperties(DBus::Message& call)
{
    auto reader = DBus::Reader {call};
    auto ids = readMenuIds(reader);
    auto names = readMenuPropertyNames(reader);

    refresh();

    auto reply = DBus::makeReply(call);

    DBus::Writer {*reply}.array(
        "(ia{sv})",
        [&](DBus::Writer& elements)
        {
            for (const auto& item: items)
                if (ids.empty() || ids.contains(item.id))
                    writeMenuItemProperties(
                        elements, item.id, getProperties(item, names));
        });

    return reply;
}

DBus::MessagePtr TrayMenu::getProperty(DBus::Message& call)
{
    auto reader = DBus::Reader {call};
    auto id = reader.int32();
    auto name = reader.string();

    refresh();

    auto* item = findItem(id);

    if (item == nullptr)
        return unknownMenuItemError(call);

    for (const auto& property: getProperties(*item, {name}))
    {
        auto reply = DBus::makeReply(call);
        DBus::Writer {*reply}.variant(property.signature, property.write);
        return reply;
    }

    return DBus::makeError(
        call, DBus::Errors::invalidArgs, "The item has no property " + name);
}

std::optional<std::int32_t> TrayMenu::handleEvent(DBus::Reader& reader)
{
    auto id = reader.int32();
    auto name = reader.string();
    auto* found = findItem(id);

    if (found == nullptr)
        return id;

    // A copy, since isEnabled may replace the menu.
    auto item = *found;

    if (name == "clicked" && item.kind == MenuEntryKind::Command
        && item.source.isEnabled())
        runAction(item.source.action);

    return {};
}

DBus::MessagePtr TrayMenu::event(DBus::Message& call)
{
    auto reader = DBus::Reader {call};

    if (handleEvent(reader))
        return unknownMenuItemError(call);

    return DBus::makeReply(call);
}

DBus::MessagePtr TrayMenu::eventGroup(DBus::Message& call)
{
    auto unknown = Ids {};
    auto anyKnown = false;
    auto events = DBus::Reader {call}.contents();

    while (!events.isAtEnd())
    {
        auto event = events.contents();

        if (auto id = handleEvent(event))
            unknown.add(*id);
        else
            anyKnown = true;
    }

    if (!unknown.empty() && !anyKnown)
        return unknownMenuItemError(call);

    auto reply = DBus::makeReply(call);
    auto writer = DBus::Writer {*reply};
    writeMenuIds(writer, unknown);
    return reply;
}

DBus::MessagePtr TrayMenu::aboutToShow(DBus::Message& call)
{
    if (findItem(DBus::Reader {call}.int32()) == nullptr)
        return unknownMenuItemError(call);

    auto needsUpdate = refresh();

    auto reply = DBus::makeReply(call);
    DBus::Writer {*reply}.boolean(needsUpdate);
    return reply;
}

DBus::MessagePtr TrayMenu::aboutToShowGroup(DBus::Message& call)
{
    auto reader = DBus::Reader {call};
    auto known = Ids {};
    auto unknown = Ids {};

    for (auto id: readMenuIds(reader))
        (findItem(id) != nullptr ? known : unknown).add(id);

    if (!unknown.empty() && known.empty())
        return unknownMenuItemError(call);

    auto needsUpdate = refresh();

    auto reply = DBus::makeReply(call);
    auto writer = DBus::Writer {*reply};
    writeMenuIds(writer, needsUpdate ? known : Ids {});
    writeMenuIds(writer, unknown);
    return reply;
}

DBus::Object TrayMenu::makeObject()
{
    auto menu = DBus::Object {};
    menu.path = "/MenuBar";
    menu.interface = "com.canonical.dbusmenu";

    menu.properties.add({"Version",
                         "u",
                         [](DBus::Writer& writer)
                         { writer.uint32(trayMenuProtocolVersion); }});
    menu.properties.add(DBus::textProperty("Status", "normal"));
    menu.properties.add(DBus::textProperty("TextDirection", "ltr"));
    menu.properties.add({"IconThemePath",
                         "as",
                         [](DBus::Writer& writer)
                         { writer.array("s", [](DBus::Writer&) {}); }});

    auto addMethod = [&](std::string name,
                         Vector<std::string> inputs,
                         Vector<std::string> outputs,
                         DBus::MessagePtr (TrayMenu::*answer)(DBus::Message&))
    {
        menu.methods.add({std::move(name),
                          std::move(inputs),
                          std::move(outputs),
                          [this, answer](DBus::Message& call)
                          { return (this->*answer)(call); }});
    };

    addMethod(
        "GetLayout", {"i", "i", "as"}, {"u", "(ia{sv}av)"}, &TrayMenu::getLayout);
    addMethod("GetGroupProperties",
              {"ai", "as"},
              {"a(ia{sv})"},
              &TrayMenu::getGroupProperties);
    addMethod("GetProperty", {"i", "s"}, {"v"}, &TrayMenu::getProperty);
    addMethod("Event", {"i", "s", "v", "u"}, {}, &TrayMenu::event);
    addMethod("EventGroup", {"a(isvu)"}, {"ai"}, &TrayMenu::eventGroup);
    addMethod("AboutToShow", {"i"}, {"b"}, &TrayMenu::aboutToShow);
    addMethod("AboutToShowGroup", {"ai"}, {"ai", "ai"}, &TrayMenu::aboutToShowGroup);

    menu.signals.add({"ItemsPropertiesUpdated", {"a(ia{sv})", "a(ias)"}});
    menu.signals.add({"LayoutUpdated", {"u", "i"}});

    return menu;
}
} // namespace eacp::Graphics
