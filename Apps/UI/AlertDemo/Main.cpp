#include <eacp/Core/Threads/Thread.h>
#include <eacp/UI/UI.h>

#include <Gallery/Demo.h>

#include <optional>
#include <string>

// Apps::showAlert, one button per kind of alert: each icon, a choice with a
// cancel button, more buttons than a message box has, one raised from a worker
// thread, and two raised at once. The button pressed is written beside them,
// so Return, Escape and the mouse can each be checked against what the options
// asked for, on every platform's dialog: NSAlert, a task dialog,
// UIAlertController, zenity or kdialog, an AlertDialog and the page's <dialog>.

namespace AlertDemoDemo
{
using namespace eacp;

namespace
{
struct Demo
{
    std::string label;
    Apps::AlertOptions options;
    bool fromWorkerThread = false;
    int count = 1;
};

Apps::AlertOptions alertOptions(std::string title,
                                std::string message,
                                Apps::AlertIcon icon,
                                Vector<std::string> buttons = {},
                                int defaultButton = 0,
                                std::optional<int> cancelButton = {})
{
    auto options = Apps::AlertOptions {};
    options.title = std::move(title);
    options.message = std::move(message);
    options.icon = icon;
    options.buttons = std::move(buttons);
    options.defaultButton = defaultButton;
    options.cancelButton = cancelButton;
    return options;
}

Vector<Demo> demos()
{
    using Apps::AlertIcon;

    return {
        {"Info",
         alertOptions("Export finished",
                      "The file was written to your Documents folder.",
                      AlertIcon::info)},
        {"Warning, three buttons",
         alertOptions("Do you want to save the changes?",
                      "Your changes will be lost if you don't save them. Return "
                      "saves, Escape cancels.",
                      AlertIcon::warning,
                      {"Save", "Don't Save", "Cancel"},
                      0,
                      2)},
        {"Error",
         alertOptions("The file could not be saved",
                      "The disk is full. Free some space and try again.",
                      AlertIcon::error)},
        {"Default is the second",
         alertOptions("Delete the preset?",
                      "Return presses Keep, the second button; there is no "
                      "cancel button, so Escape does nothing.",
                      AlertIcon::warning,
                      {"Delete", "Keep"},
                      1)},
        {"Default is also cancel",
         alertOptions("Discard the recording?",
                      "Keep is both the default and the cancel button: Return and "
                      "Escape both answer 1.",
                      AlertIcon::warning,
                      {"Discard", "Keep"},
                      1,
                      1)},
        {"Five buttons",
         alertOptions("Pick one",
                      "More buttons than a message box has.",
                      AlertIcon::info,
                      {"One", "Two", "Three", "Four", "Five"},
                      2,
                      4)},
        {"From a worker thread",
         alertOptions("Raised off the main thread",
                      "showAlert was called from a worker; this is on the main "
                      "thread all the same.",
                      AlertIcon::info),
         true},
        {"Two in a row",
         alertOptions("One of two",
                      "Two alerts raised at once come up one after the other. Quit "
                      "while this one is up: both are answered with the cancel "
                      "button, 0, and the app quits.",
                      AlertIcon::warning,
                      {"Keep", "Delete"},
                      1,
                      0),
         false,
         2},
    };
}

struct Content final : UI::Component
{
    Content()
    {
        for (auto& demo: all)
        {
            auto& button = buttons.createNew(demo.label);
            button.onClick = [this, &demo] { show(demo); };
            addAndMakeVisible(button);
        }

        answer.setFontSize(15.f);
        addAndMakeVisible(answer);
    }

    void paint(UI::Graphics& g) override
    {
        g.fillAll(getHostTheme().get(UI::ThemeKeys::background));
    }

    void resized() override
    {
        auto area = getLocalBounds().inset(24.f);
        auto isNarrow = area.w < 560.f;
        auto column = isNarrow ? area : area.removeFromLeft(240.f);

        for (auto& button: buttons)
        {
            button->setBounds(column.removeFromTop(36.f));
            column.removeFromTop(10.f);
        }

        if (isNarrow)
            area = column;
        else
            area.removeFromLeft(24.f);

        answer.setBounds(area.removeFromTop(36.f));
    }

private:
    void show(const Demo& demo)
    {
        auto onDismissed = [this, demo](int button)
        {
            auto& names = demo.options.buttons;
            auto name = button < names.size() ? names[button] : std::string {"OK"};

            answer.setText(
                Strings::format("{}: pressed {} ({})", demo.label, button, name));
        };

        if (!demo.fromWorkerThread || !Platform::hasThreads())
        {
            for (auto shown = 0; shown < demo.count; ++shown)
                Apps::showAlert(demo.options, onDismissed);

            return;
        }

        Threads::Thread([options = demo.options, onDismissed]
                        { Apps::showAlert(options, onDismissed); })
            .join();
    }

    Vector<Demo> all = demos();
    OwnedVector<UI::Button> buttons;
    UI::Label answer {"Nothing pressed yet"};
};

Graphics::WindowOptions makeOptions()
{
    return {.title = "Alert Demo", .width = 760, .height = 440};
}

struct App
{
    UI::HostFor<Content> host {{.fontPointSize = 13.f}};
    Graphics::Window window {host, makeOptions()};
};
} // namespace
} // namespace AlertDemoDemo

EACP_DEMO(AlertDemo)
{
    return eacp::Apps::run<App>();
}
