#pragma once

#include "Menu.h"
#include "../Window/WindowInput.h"

#include <memory>

// See Docs/Linux.md, "Menu bar".

namespace eacp::Graphics
{
class LinuxWindowNative;
struct LinuxWindowSurface;

class LinuxMenuBarPresenter
{
public:
    virtual ~LinuxMenuBarPresenter() = default;

    virtual View& getView() = 0;

    // In points.
    virtual float getHeight() const = 0;

    virtual void layout(Rect windowBounds) = 0;

    virtual bool isMenuOpen() const = 0;
    virtual void dismissMenu() = 0;

    // True while a menu is open, which takes every key.
    virtual bool keyPressed(const KeyEvent& event) = 0;
};

// The presenter calls `layoutChanged` when a menu opens or closes.
using LinuxMenuBarPresenterFactory =
    std::function<std::unique_ptr<LinuxMenuBarPresenter>(const MenuBar& bar,
                                                         Callback layoutChanged)>;

void setLinuxMenuBarPresenterFactory(LinuxMenuBarPresenterFactory factory);

// Owned by the window's LinuxWindowState.
class LinuxWindowMenuBar final : WindowInputListener
{
public:
    LinuxWindowMenuBar(LinuxWindowNative& nativeToUse, const MenuBar& barToUse);
    ~LinuxWindowMenuBar() override;

    LinuxWindowMenuBar(const LinuxWindowMenuBar&) = delete;
    LinuxWindowMenuBar& operator=(const LinuxWindowMenuBar&) = delete;

    float getHeight() const;

    // After the bar it replaces is gone.
    void attach();

private:
    void layout();
    bool filterKey(const KeyEvent& event);
    void windowActivationChanged(bool isKey) override;

    LinuxWindowNative& native;
    LinuxWindowSurface& surface;
    WindowInputTap& input;
    MenuBar bar;
    std::unique_ptr<LinuxMenuBarPresenter> presenter;
};
} // namespace eacp::Graphics
