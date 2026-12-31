#include "RemotePane.h"

#include <eacp/Core/Process/Process.h>

#include <Gallery/Demo.h>

#include <algorithm>
#include <functional>
#include <optional>
#include <string>

// One component class twice: drawn by this process on the left and by a second
// one, docked as a UI::RemoteView, on the right. Drag the divider and the card.

namespace RemoteViewDemoDemo
{
namespace
{
constexpr auto windowPadding = 12.f;
constexpr auto dividerWidth = 10.f;
constexpr auto narrowestPane = 200.f;
constexpr auto cardWidth = 210.f;
constexpr auto cardHeight = 70.f;

struct Divider final : UI::Component
{
    Divider()
    {
        setInterceptsMouseClicks(true);
        setMouseCursor(eacp::Graphics::MouseCursor::ResizeLeftRight);
    }

    void paint(UI::Graphics& g) override
    {
        g.setColour(getHostTheme().get(isMouseOver() ? UI::ThemeKeys::accent
                                                     : UI::ThemeKeys::outline));
        g.fillRoundedRect(getLocalBounds().inset(3.f, 0.f), 2.f);
    }

    void mouseEnter(const UI::MouseEvent&) override { repaint(); }
    void mouseExit(const UI::MouseEvent&) override { repaint(); }

    void mouseDrag(const UI::MouseEvent& event) override
    {
        onDrag(getBounds().x + event.position.x - getWidth() * 0.5f);
    }

    std::function<void(float x)> onDrag = [](float) {};
};

// Translucent, and drawn by this process whichever panel it lies over.
struct FloatingCard final : UI::Component
{
    FloatingCard() { setInterceptsMouseClicks(true); }

    void paint(UI::Graphics& g) override
    {
        const auto area = getLocalBounds();
        const auto& theme = getHostTheme();

        g.setColour(theme.get(UI::ThemeKeys::accent).withAlpha(0.45f));
        g.fillRoundedRect(area, 10.f);

        g.setColour(theme.get(UI::ThemeKeys::text));
        g.drawRoundedRect(area.inset(0.5f, 0.5f), 10.f);
        g.drawText("Host overlay, drag me", area, UI::Justification::Centred);
    }

    void mouseDown(const UI::MouseEvent& event) override { heldAt = event.position; }

    void mouseDrag(const UI::MouseEvent& event) override
    {
        const auto& area = getBounds();

        wasMoved = true;
        setBounds({area.x + event.position.x - heldAt.x,
                   area.y + event.position.y - heldAt.y,
                   area.w,
                   area.h});
    }

    bool wasMoved = false;

private:
    UI::Point heldAt;
};

struct DemoRoot final : UI::Component
{
    DemoRoot()
    {
        localCaption.setText(
            Strings::format("In this process ({})", Processes::currentProcessId()));

        divider.onDrag = [this](float x) { divideAt(x); };

        addChildren({killButton, hangButton, restartButton, status});
        addChildren({localCaption, localPanel, divider, remoteCaption});

        if (UI::RemoteView::isSupported())
            addRemotePane();
        else
            showUnsupported();

        addAndMakeVisible(card);
    }

    void resized() override
    {
        auto area = getLocalBounds().inset(windowPadding);

        auto toolbar = area.removeFromTop(28.f);

        for (auto* button: {&killButton, &hangButton, &restartButton})
        {
            button->setBounds(toolbar.removeFromLeft(110.f));
            toolbar.removeFromLeft(8.f);
        }

        status.setBounds(toolbar);
        area.removeFromTop(windowPadding);

        panes = area;

        const auto widest =
            std::max(narrowestPane, area.w - dividerWidth - narrowestPane);
        const auto localWidth = std::clamp(
            area.w * dividedAt - dividerWidth * 0.5f, narrowestPane, widest);

        layOutPane(area.removeFromLeft(localWidth), localCaption, localPanel);
        divider.setBounds(area.removeFromLeft(dividerWidth));

        if (remotePane.has_value())
            layOutPane(area, remoteCaption, *remotePane);
        else
            layOutPane(area, remoteCaption, unsupported);

        if (!card.wasMoved)
            card.setBounds({area.x + area.w - cardWidth - 24.f,
                            area.y + area.h - cardHeight - 24.f,
                            cardWidth,
                            cardHeight});
    }

private:
    static void layOutPane(UI::Rect area, UI::Label& caption, UI::Component& content)
    {
        caption.setBounds(area.removeFromTop(24.f));
        content.setBounds(area);
    }

    void addRemotePane()
    {
        remotePane.emplace();
        remotePane->onChange = [this] { showRemoteState(); };

        killButton.onClick = [this] { remotePane->kill(); };
        hangButton.onClick = [this] { remotePane->hang(); };
        restartButton.onClick = [this] { remotePane->restart(); };

        addAndMakeVisible(*remotePane);
        showRemoteState();
    }

    void showUnsupported()
    {
        remoteCaption.setText("In another process");
        unsupported.setJustification(UI::Justification::Centred);
        unsupported.setThemeColour(UI::ThemeKeys::dimText);
        addAndMakeVisible(unsupported);
    }

    void showRemoteState()
    {
        remoteCaption.setText(
            Strings::format("In another process ({})", remotePane->getProcessId()));
        status.setText("Remote view: " + remotePane->describeState());
    }

    void divideAt(float x)
    {
        dividedAt = (x + dividerWidth * 0.5f - panes.x) / panes.w;
        resized();
    }

    UI::Rect panes;
    float dividedAt = 0.5f;

    UI::Button killButton {"Kill"};
    UI::Button hangButton {"Hang 5 s"};
    UI::Button restartButton {"Restart"};
    UI::Label status;

    UI::Label localCaption;
    DemoPanel localPanel;
    Divider divider;

    UI::Label remoteCaption;
    std::optional<RemotePane> remotePane;
    UI::Label unsupported {"RemoteView is not supported here yet"};

    FloatingCard card;
};

Graphics::WindowOptions makeOptions()
{
    return {.title = "eacp UI — RemoteView",
            .width = 900,
            .height = 560,
            .minWidth = 560,
            .minHeight = 400};
}
} // namespace
} // namespace RemoteViewDemoDemo

EACP_DEMO(RemoteViewDemo)
{
    Apps::setCommandLineArgs(argc, argv);

    if (UI::RemoteViewClient::isRequested() && argc > 1)
        return Apps::run<PanelProcess>(std::string {argv[1]});

    return Graphics::runWindowedApp<UI::HostFor<DemoRoot>>(
        makeOptions(), UI::HostOptions {.fontPointSize = fontPointSize});
}
