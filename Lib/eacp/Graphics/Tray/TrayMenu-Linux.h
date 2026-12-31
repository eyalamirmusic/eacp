#pragma once

#include "../DBus/DBusObject-Linux.h"
#include "../Menu/MenuCommands.h"

namespace eacp::Graphics
{
// The com.canonical.dbusmenu object a tray host reads an icon's menu from.
class TrayMenu
{
public:
    // Called from inside a D-Bus handler: defer the action.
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

    struct Item
    {
        State askForState() const;

        int id = 0;
        int parentId = 0;
        MenuEntryKind kind = MenuEntryKind::Submenu;
        MenuItem source;
        State lastSentState;
    };

    using Names = Vector<std::string>;
    using Ids = Vector<std::int32_t>;

    void clear();
    void addItems(const Menu& menu, int parentId);
    const Item* findItem(int id) const;

    // Returns whether anything changed. May replace the menu, which invalidates
    // every Item pointer.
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

    // Returns the event's item id if it is unknown.
    std::optional<std::int32_t> handleEvent(DBus::Reader& reader);

    RunAction runAction = [](const MenuAction&) {};
    EmitSignal emitSignal = [](const std::string&, const DBus::Writer::Fill&) {};

    // Depth-first, the root first.
    Vector<Item> items;
    int nextUnusedId = 1;
    std::uint32_t revision = 0;

    DBus::Object object;
};
} // namespace eacp::Graphics
