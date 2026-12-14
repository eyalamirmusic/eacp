#include <eacp/Core/App/Haptics.h>
#include <eacp/UI/UI.h>

#include <Gallery/Demo.h>

#include <string>

// Haptics, one button per tap the API offers: the five impacts, a selection
// change, the three notifications, and a sharp and a dull transient. Below
// them a pad plays a transient on every press, harder towards the top and
// sharper towards the right, as an instrument's note would. Whether this
// device can play haptics at all, and what was played last, are written above
// the pad. Felt on an iPhone, and on a Mac through a Force Touch trackpad.

namespace HapticsDemoDemo
{
using namespace eacp;

namespace
{
struct Tap
{
    std::string label;
    Haptics::Feedback feedback;
};

Haptics::Feedback impactTap(Haptics::Impact style)
{
    auto feedback = Haptics::Feedback {};
    feedback.impact = style;
    return feedback;
}

Haptics::Feedback notificationTap(Haptics::Notification type)
{
    auto feedback = Haptics::Feedback {};
    feedback.kind = Haptics::Feedback::Kind::notification;
    feedback.notification = type;
    return feedback;
}

Haptics::Feedback transientTap(float intensity, float sharpness)
{
    auto feedback = Haptics::Feedback {};
    feedback.kind = Haptics::Feedback::Kind::transient;
    feedback.intensity = intensity;
    feedback.sharpness = sharpness;
    return feedback;
}

Haptics::Feedback selectionTap()
{
    auto feedback = Haptics::Feedback {};
    feedback.kind = Haptics::Feedback::Kind::selection;
    return feedback;
}

Vector<Tap> taps()
{
    using Haptics::Impact;
    using Haptics::Notification;

    return {
        {"Light impact", impactTap(Impact::light)},
        {"Medium impact", impactTap(Impact::medium)},
        {"Heavy impact", impactTap(Impact::heavy)},
        {"Soft impact", impactTap(Impact::soft)},
        {"Rigid impact", impactTap(Impact::rigid)},
        {"Selection", selectionTap()},
        {"Success", notificationTap(Notification::success)},
        {"Warning", notificationTap(Notification::warning)},
        {"Error", notificationTap(Notification::error)},
        {"Sharp transient", transientTap(1.f, 1.f)},
        {"Dull transient", transientTap(1.f, 0.f)},
    };
}

std::string availability()
{
    return Haptics::isAvailable() ? "Haptics available" : "Haptics unavailable";
}

struct Pad final : UI::Component
{
    void paint(UI::Graphics& g) override
    {
        auto& theme = getHostTheme();
        g.setColour(
            theme.get(isDown ? UI::ThemeKeys::accent : UI::ThemeKeys::panel));
        g.fillRoundedRect(getLocalBounds(), 12.f);
    }

    void mouseDown(const UI::MouseEvent& event) override
    {
        auto bounds = getLocalBounds();
        auto intensity = 1.f - event.position.y / std::max(bounds.h, 1.f);
        auto sharpness = event.position.x / std::max(bounds.w, 1.f);

        Haptics::transient(intensity, sharpness);
        onTap(Strings::format("Pad: transient, intensity {:.2f}, sharpness {:.2f}",
                              Haptics::Detail::clampUnit(intensity),
                              Haptics::Detail::clampUnit(sharpness)));

        isDown = true;
        repaint();
    }

    void mouseUp(const UI::MouseEvent&) override
    {
        isDown = false;
        repaint();
    }

    std::function<void(std::string)> onTap = [](std::string) {};
    bool isDown = false;
};

struct Content final : UI::Component
{
    Content()
    {
        for (auto& tap: all)
        {
            auto& button = buttons.createNew(tap.label);
            button.onClick = [this, &tap] { play(tap); };
            addAndMakeVisible(button);
        }

        status.setFontSize(15.f);
        addAndMakeVisible(status);

        pad.onTap = [this](std::string text) { status.setText(std::move(text)); };
        addAndMakeVisible(pad);

        Haptics::prepare();
    }

    void paint(UI::Graphics& g) override
    {
        g.fillAll(getHostTheme().get(UI::ThemeKeys::background));
    }

    void resized() override
    {
        constexpr auto rowHeight = 32.f;
        constexpr auto gap = 8.f;

        auto area = getLocalBounds().inset(16.f);
        auto columns = area.w < 560.f ? 2 : 3;
        auto columnWidth = (area.w - gap * float(columns - 1)) / float(columns);

        for (auto index = 0; index < (int) buttons.size(); ++index)
        {
            auto column = index % columns;
            auto row = index / columns;

            buttons[index]->setBounds({area.x + float(column) * (columnWidth + gap),
                                       area.y + float(row) * (rowHeight + gap),
                                       columnWidth,
                                       rowHeight});
        }

        auto rows = ((int) buttons.size() + columns - 1) / columns;
        area.removeFromTop(float(rows) * (rowHeight + gap));

        status.setBounds(area.removeFromTop(36.f));
        area.removeFromTop(gap);
        pad.setBounds(area);
    }

private:
    void play(const Tap& tap)
    {
        Haptics::play(tap.feedback);
        status.setText(Strings::format("{}: {}", availability(), tap.label));
    }

    Vector<Tap> all = taps();
    OwnedVector<UI::Button> buttons;
    UI::Label status {availability()};
    Pad pad;
};

Graphics::WindowOptions makeOptions()
{
    return {.title = "Haptics Demo", .width = 760, .height = 560};
}

struct App
{
    UI::HostFor<Content> host {{.fontPointSize = 13.f}};
    Graphics::Window window {host, makeOptions()};
};
} // namespace
} // namespace HapticsDemoDemo

EACP_DEMO(HapticsDemo)
{
    return eacp::Apps::run<App>();
}
