#pragma once

#include "../DBus/DBusObject-Linux.h"
#include "../Menu/MenuCommands.h"

namespace eacp::Graphics
{
// The com.canonical.dbusmenu object a tray host reads an icon's menu from and
// sends clicks to. It answers messages and holds no connection, so a test can
// ask it directly.
class TrayMenu
{
public:
    // Called from inside a D-Bus handler, so it must put the action off.
    using RunAction = std::function<void(const MenuAction& action)>;

    using EmitSignal = std::function<void(const std::string& name,
                                          const DBus::Writer::Fill& arguments)>;

    TrayMenu(RunAction runActionToUse, EmitSignal emitSignalToUse);

    TrayMenu(const TrayMenu&) = delete;
    TrayMenu& operator=(const TrayMenu&) = delete;

    void setMenu(const Menu& menu);

    // True also for a menu with nothing in it to choose.
    bool isEmpty() const { return items.size() == 1; }

    const DBus::Object& getObject() const { return object; }

private:
    struct State
    {
        bool operator==(const State&) const = default;

        bool isEnabled = true;
        bool isChecked = false;
    };

    // `state` is what hosts were last told.
    struct Item
    {
        State askForState() const;

        int id = 0;
        int parentId = 0;
        MenuEntryKind kind = MenuEntryKind::Submenu;
        MenuItem source;
        State state;
    };

    using Names = Vector<std::string>;
    using Ids = Vector<std::int32_t>;

    void clear();
    void addItems(const Menu& menu, int parentId);
    const Item* findItem(int id) const;

    // Asks every item for its state again and tells hosts what changed.
    // Returns whether anything did. The application's answers may replace the
    // menu, so no Item outlives this.
    bool refresh();

    static Vector<DBus::Property> getProperties(const Item& item,
                                                const Names& names);
    void writeLayout(DBus::Writer& writer,
                     const Item& item,
                     int depth,
                     const Names& names) const;

    DBus::Object makeObject();
    DBus::MessagePtr getLayout(DBus::Message& call);
    DBus::MessagePtr getGroupProperties(DBus::Message& call);
    DBus::MessagePtr getProperty(DBus::Message& call);
    DBus::MessagePtr event(DBus::Message& call);
    DBus::MessagePtr eventGroup(DBus::Message& call);
    DBus::MessagePtr aboutToShow(DBus::Message& call);
    DBus::MessagePtr aboutToShowGroup(DBus::Message& call);

    // Reads an item id and an event name. Returns the id if it is unknown.
    std::optional<std::int32_t> handleEvent(DBus::Reader& reader);

    RunAction runAction = [](const MenuAction&) {};
    EmitSignal emitSignal = [](const std::string&, const DBus::Writer::Fill&) {};

    // Depth-first, the root first. Ids are never used again, so a click on a
    // menu since replaced finds nothing.
    Vector<Item> items;
    int nextId = 1;
    std::uint32_t revision = 0;

    DBus::Object object;
};
} // namespace eacp::Graphics
