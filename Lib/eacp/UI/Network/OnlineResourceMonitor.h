#pragma once

#include <eacp/Network/OnlineResource/OnlineResources.h>
#include <eacp/UI/Widgets/ListBox.h>
#include <eacp/UI/Widgets/Widgets.h>

namespace eacp::Threads
{
class Timer;
}

namespace eacp::UI
{
// The OnlineResources registry as a list that keeps itself up to date, with
// buttons acting on the selected row.
class OnlineResourceMonitor final
    : public Component
    , private ListBoxModel
{
public:
    OnlineResourceMonitor();
    ~OnlineResourceMonitor() override;

    const Vector<OnlineResources::Entry>& getRows() const;
    std::optional<OnlineResources::Entry> getSelectedEntry() const;

    // Runs on every registry change; call it to read the rows without pumping
    // the loop.
    void refresh();

    void fetchSelected();
    void cancelSelected();
    void removeSelected();

    // Deletes the registry's directory once the transfers it cancels have
    // stopped.
    void clearAll();

    void resized() override;

private:
    int getNumRows() override;
    void paintRow(Graphics& g,
                  int row,
                  const Rect& rowBounds,
                  bool selected) override;
    void selectedRowChanged(int row) override;
    void rowDoubleClicked(int row) override;

    void updateButtons();
    void updateSummary();
    void updatePolling();
    void finishPendingClear();

    Vector<OnlineResources::Entry> rows;
    OnlineResources::ListenerId listenerId = 0;
    OwningPointer<Threads::Timer> poll;
    bool clearPending = false;

    Label title;
    Label location;
    Label summary;
    ListBox list;
    Button fetchButton {"Fetch"};
    Button cancelButton {"Cancel"};
    Button removeButton {"Delete copy"};
    Button clearButton {"Clear all"};
};
} // namespace eacp::UI
