#include <eacp/Core/App/ScreenAwake.h>
#include <eacp/UI/UI.h>

#include <Gallery/Demo.h>

#include <optional>
#include <string>

// Apps::KeepScreenAwake, two holders of it behind two checkboxes: the screen
// stays awake while either is ticked and is let go when both are cleared. The
// line under them says whether the platform can keep the screen awake at all,
// and whether it is being asked to. On macOS `pmset -g assertions` lists the
// assertion while a box is ticked.

namespace ScreenAwakeDemoDemo
{
using namespace eacp;

namespace
{
std::string yesNo(bool value)
{
    return value ? "yes" : "no";
}

struct Content final : UI::Component
{
    Content()
    {
        for (auto index = 0; index < 2; ++index)
        {
            auto& box = boxes.createNew(
                Strings::format("Keep the screen awake (holder {})", index + 1));
            box.onChange = [this, index](bool checked) { hold(index, checked); };
            addAndMakeVisible(box);
        }

        status.setFontSize(15.f);
        addAndMakeVisible(status);
        updateStatus();
    }

    void paint(UI::Graphics& g) override
    {
        g.fillAll(getHostTheme().get(UI::ThemeKeys::background));
    }

    void resized() override
    {
        auto area = getLocalBounds().inset(24.f);

        for (auto& box: boxes)
        {
            box->setBounds(area.removeFromTop(32.f));
            area.removeFromTop(10.f);
        }

        area.removeFromTop(10.f);
        status.setBounds(area.removeFromTop(36.f));
    }

private:
    void hold(int index, bool checked)
    {
        auto& holder = index == 0 ? first : second;

        if (checked)
            holder.emplace();
        else
            holder.reset();

        updateStatus();
    }

    void updateStatus()
    {
        status.setText(Strings::format("Supported: {}. Kept awake: {}.",
                                       yesNo(Apps::canKeepScreenAwake()),
                                       yesNo(Apps::isScreenKeptAwake())));
    }

    OwnedVector<UI::Checkbox> boxes;
    UI::Label status;
    std::optional<Apps::KeepScreenAwake> first;
    std::optional<Apps::KeepScreenAwake> second;
};

Graphics::WindowOptions makeOptions()
{
    return {.title = "Screen Awake Demo", .width = 520, .height = 240};
}

struct App
{
    UI::HostFor<Content> host {{.fontPointSize = 13.f}};
    Graphics::Window window {host, makeOptions()};
};
} // namespace
} // namespace ScreenAwakeDemoDemo

EACP_DEMO(ScreenAwakeDemo)
{
    return eacp::Apps::run<App>();
}
