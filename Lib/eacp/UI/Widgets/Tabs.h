#pragma once

#include "Widgets.h"

#include <string>

namespace eacp::UI
{
class TabBar final : public Component
{
public:
    TabBar();

    // The first tab added is selected, silently.
    void addTab(std::string name);
    void clearTabs();

    int getNumTabs() const;
    const std::string& getTabName(int index) const;

    // An index naming no tab is ignored.
    void setCurrentTabIndex(int index, bool notify = false);
    int getCurrentTabIndex() const;

    // Empty for an index naming no tab.
    Rect getTabBounds(int index) const;

    // -1 for none.
    int getTabAt(Point localPosition) const;

    void setAccentColour(const Color& colour);

    std::function<void(int)> onChange = [](int) {};

    void paint(Graphics& g) override;

    void mouseDown(const MouseEvent& event) override;
    void mouseMove(const MouseEvent& event) override;
    void mouseExit(const MouseEvent&) override;

private:
    Vector<std::string> names;
    std::optional<Color> accent;
    int currentIndex = -1;
    int hoveredIndex = -1;
};

// A TabBar along the top edge; every page but the current one is hidden.
class TabbedComponent final : public Component
{
public:
    TabbedComponent();

    // `page` is not owned and must outlive this component; it is resized to the
    // page area.
    void addTab(std::string name, Component& page);

    void setCurrentTabIndex(int index, bool notify = false);
    int getCurrentTabIndex() const;
    int getNumTabs() const;

    // Null while there are no tabs.
    Component* getCurrentPage() const;

    void setTabBarHeight(float newHeight);
    float getTabBarHeight() const;

    // Select through this component's setCurrentTabIndex, not the bar's.
    TabBar& getTabBar();

    Rect getPageArea() const;

    std::function<void(int)> onChange = [](int) {};

    void resized() override;

private:
    void showPage(int index);

    TabBar tabs;
    Vector<Component*> pages;
    float tabBarHeight = 28.f;
};
} // namespace eacp::UI
