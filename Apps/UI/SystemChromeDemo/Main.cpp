#include <eacp/UI/UI.h>

#include <Gallery/Demo.h>

#include <array>
#include <string>

// The system chrome around a full-screen window, changed while it is up: the
// status bar and its text, the home indicator fading, the bottom edge's system
// gesture deferred, and the orientations the window may be turned to, locked
// to the one it is in at a tap. The line under them says which of these the
// platform acts on and the way up the window is. Only iOS acts on any of them;
// elsewhere the window keeps the values and nothing changes on screen.

namespace SystemChromeDemoDemo
{
using namespace eacp;
using Graphics::InterfaceOrientation;
using Graphics::InterfaceOrientations;
using Graphics::SystemStatusBar;

namespace
{
std::string yesNo(bool value)
{
    return value ? "yes" : "no";
}

std::string nameOf(SystemStatusBar statusBar)
{
    switch (statusBar)
    {
        case SystemStatusBar::Hidden:
            return "hidden";
        case SystemStatusBar::Automatic:
            return "automatic";
        case SystemStatusBar::LightText:
            return "light text";
        case SystemStatusBar::DarkText:
            return "dark text";
    }

    return {};
}

std::string nameOf(std::optional<InterfaceOrientation> orientation)
{
    if (!orientation)
        return "unknown";

    switch (*orientation)
    {
        case InterfaceOrientation::Portrait:
            return "portrait";
        case InterfaceOrientation::PortraitUpsideDown:
            return "portrait upside down";
        case InterfaceOrientation::LandscapeLeft:
            return "landscape left";
        case InterfaceOrientation::LandscapeRight:
            return "landscape right";
    }

    return {};
}

std::string shortNameOf(InterfaceOrientation orientation)
{
    switch (orientation)
    {
        case InterfaceOrientation::Portrait:
            return "portrait";
        case InterfaceOrientation::PortraitUpsideDown:
            return "upside down";
        case InterfaceOrientation::LandscapeLeft:
            return "left";
        case InterfaceOrientation::LandscapeRight:
            return "right";
    }

    return {};
}

std::string nameOf(InterfaceOrientations orientations)
{
    auto names = std::string {};

    for (auto orientation: {InterfaceOrientation::Portrait,
                            InterfaceOrientation::PortraitUpsideDown,
                            InterfaceOrientation::LandscapeLeft,
                            InterfaceOrientation::LandscapeRight})
    {
        if (!orientations.contains(orientation))
            continue;

        if (!names.empty())
            names += ", ";

        names += shortNameOf(orientation);
    }

    return names;
}

SystemStatusBar nextAfter(SystemStatusBar statusBar)
{
    switch (statusBar)
    {
        case SystemStatusBar::Hidden:
            return SystemStatusBar::Automatic;
        case SystemStatusBar::Automatic:
            return SystemStatusBar::LightText;
        case SystemStatusBar::LightText:
            return SystemStatusBar::DarkText;
        case SystemStatusBar::DarkText:
            return SystemStatusBar::Hidden;
    }

    return SystemStatusBar::Hidden;
}

struct Content final : UI::Component
{
    Content()
    {
        statusBar.onClick = [this]
        {
            change([this]
                   { window->setStatusBar(nextAfter(window->getStatusBar())); });
        };

        homeIndicator.onChange = [this](bool checked)
        {
            change([this, checked] { window->setHomeIndicatorAutoHidden(checked); });
        };

        bottomEdge.onChange = [this](bool checked)
        {
            change([this, checked]
                   { window->setSystemGestureDeferredEdges({.bottom = checked}); });
        };

        addOrientationButton("Any way up", InterfaceOrientations::all());
        addOrientationButton("Portrait", InterfaceOrientations::portrait());
        addOrientationButton("Landscape", InterfaceOrientations::landscape());

        auto& lock = buttons.createNew("Lock to the way up it is now");
        lock.onClick = [this]
        { change([this] { window->lockOrientationToCurrent(); }); };

        addAndMakeVisible(statusBar);
        addAndMakeVisible(homeIndicator);
        addAndMakeVisible(bottomEdge);

        for (auto& button: buttons)
            addAndMakeVisible(*button);

        for (auto& line: lines)
        {
            line.setFontSize(13.f);
            addAndMakeVisible(line);
        }
    }

    void attach(Graphics::Window& windowToChange)
    {
        window = &windowToChange;
        updateStatus();
    }

    void paint(UI::Graphics& g) override
    {
        g.fillAll(getHostTheme().get(UI::ThemeKeys::background));
    }

    // Turning the device resizes the window, so the way up is read again here.
    void resized() override
    {
        auto area = getLocalBounds().inset(24.f);
        auto isWide = area.w > area.h;
        auto statusArea = isWide ? area.removeFromRight(area.w * 0.45f) : area;

        if (isWide)
            area.removeFromRight(24.f);

        statusBar.setBounds(area.removeFromTop(36.f));
        area.removeFromTop(10.f);

        for (auto* box: {&homeIndicator, &bottomEdge})
        {
            box->setBounds(area.removeFromTop(32.f));
            area.removeFromTop(10.f);
        }

        for (auto& button: buttons)
        {
            button->setBounds(area.removeFromTop(36.f));
            area.removeFromTop(10.f);
        }

        if (!isWide)
            statusArea = area;

        for (auto& line: lines)
            line.setBounds(statusArea.removeFromTop(24.f));

        updateStatus();
    }

private:
    void addOrientationButton(const std::string& label,
                              InterfaceOrientations orientations)
    {
        auto& button = buttons.createNew(label);
        button.onClick = [this, orientations]
        {
            change([this, orientations]
                   { window->setSupportedOrientations(orientations); });
        };
    }

    template <typename Change>
    void change(Change&& toMake)
    {
        if (window == nullptr)
            return;

        toMake();
        updateStatus();
    }

    void updateStatus()
    {
        if (window == nullptr)
            return;

        auto acted = Graphics::getSystemChromeSupport();

        statusBar.setText(
            Strings::format("Status bar: {}", nameOf(window->getStatusBar())));

        auto texts = std::array {
            Strings::format("Acts on the status bar: {}, home indicator: {}",
                            yesNo(acted.statusBar),
                            yesNo(acted.homeIndicator)),
            Strings::format("Acts on edge gestures: {}, orientation lock: {}",
                            yesNo(acted.systemGestureEdges),
                            yesNo(acted.orientationLock)),
            Strings::format("Way up: {}", nameOf(window->getInterfaceOrientation())),
            Strings::format("Allowed: {}",
                            nameOf(window->getSupportedOrientations()))};

        for (auto index = 0u; index < texts.size(); ++index)
            lines[index].setText(texts[index]);
    }

    Graphics::Window* window = nullptr;

    UI::Button statusBar {"Status bar"};
    UI::Checkbox homeIndicator {"Let the home indicator fade"};
    UI::Checkbox bottomEdge {"Defer the bottom edge's system gesture"};
    OwnedVector<UI::Button> buttons;
    std::array<UI::Label, 4> lines;
};

Graphics::WindowOptions makeOptions()
{
    return {.title = "System Chrome Demo", .width = 520, .height = 520};
}

struct App
{
    App() { host.root.attach(window); }

    UI::HostFor<Content> host {{.fontPointSize = 13.f}};
    Graphics::Window window {host, makeOptions()};
};
} // namespace
} // namespace SystemChromeDemoDemo

EACP_DEMO(SystemChromeDemo)
{
    return eacp::Apps::run<App>();
}
