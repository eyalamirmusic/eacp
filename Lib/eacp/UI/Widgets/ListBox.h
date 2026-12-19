#pragma once

#include "Widgets.h"

#include <string>

namespace eacp::UI
{
struct ListBoxModel
{
    virtual ~ListBoxModel() = default;

    virtual int getNumRows() = 0;

    // Draws the selection too. `rowBounds` is in the ListBox's coordinates,
    // already scrolled.
    virtual void
        paintRow(Graphics& g, int row, const Rect& rowBounds, bool selected) = 0;

    // After paintRow, for every column; never in a list without columns.
    virtual void paintCell(Graphics&, int, int, const Rect&, bool);

    virtual void selectedRowChanged(int);
    virtual void rowDoubleClicked(int);

    // After the selection moves to the row. `event.position` is in the
    // ListBox's coordinates.
    virtual void rowClicked(int row, const MouseEvent& event);
};

class ListBox final : public Component
{
public:
    struct Column
    {
        std::string name;
        float width = 100.f;
    };

    ListBox();

    // Not owned; must outlive the list. Re-reads the row count.
    void setModel(ListBoxModel* newModel);
    ListBoxModel* getModel() const;

    void setRowHeight(float newHeight);
    float getRowHeight() const;

    // Re-reads the row count and clamps the selection and scroll, silently.
    void updateContent();
    int getNumRows() const;

    // -1 deselects; any other row outside the list is ignored. Does not scroll.
    void setSelectedRow(int row, bool notify = false);
    int getSelectedRow() const;

    // A row already in view does not move the list.
    void scrollToRow(int row);

    void setScrollPosition(float newOffset);
    float getScrollPosition() const;

    // -1 over the header, below the last row, or outside.
    int getRowAt(Point localPosition) const;

    // Also for rows scrolled out of view.
    Rect getRowBounds(int row) const;

    Rect getRowArea() const;

    // Columns show the header and make the model paint cells.
    void setColumns(Vector<Column> newColumns);
    const Vector<Column>& getColumns() const;

    void setHeaderHeight(float newHeight);

    // Zero while there are no columns.
    float getHeaderHeight() const;

    // Empty for a column that does not exist.
    Rect getColumnBounds(int column, const Rect& rowBounds) const;

    void paint(Graphics& g) override;

    // A mouse selects on the press, a touch on the release of a tap.
    void mouseDown(const MouseEvent& event) override;
    void mouseDrag(const MouseEvent& event) override;
    void mouseUp(const MouseEvent& event) override;
    void mouseCancel(const MouseEvent&) override;
    bool mouseWheelMove(const MouseEvent& event) override;

    bool claimsTouchDrag(const MouseEvent& event) override;
    bool advanceAnimation(double seconds) override;

    bool isFlinging() const;

private:
    void paintHeader(Graphics& g);
    void paintRows(Graphics& g);
    void paintScrollIndicator(Graphics& g);

    void selectRowAt(const MouseEvent& event);

    float maximumScroll() const;

    TouchScrolling touchScroll {*this};

    ListBoxModel* model = nullptr;

    Vector<Column> columns;

    int numRows = 0;

    int selectedRow = -1;
    float rowHeight = 22.f;
    float headerHeight = 24.f;
    float scrollOffset = 0.f;
};
} // namespace eacp::UI
