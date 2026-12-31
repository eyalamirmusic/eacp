#include "RemotePane.h"

#include <eacp/Core/Process/Process.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/Time.h>

#include <Gallery/Demo.h>

namespace RemoteViewDemoDemo
{
namespace
{
constexpr auto hangCommand = "hang";
constexpr auto hangDuration = Time::MS {5000};

std::string makeCommandChannelName()
{
    return Strings::format("remote-view-demo-{}", Processes::currentProcessId());
}

Processes::ProcessOptions panelProcessOptions(const std::string& channelName)
{
    auto options = Processes::ProcessOptions {};
    options.executable = Files::executablePath().str();
    options.arguments = Gallery::relaunchArguments();
    options.arguments.add(channelName);
    options.captureOutput = false;
    return options;
}

std::string nameOf(UI::RemoteView::State state)
{
    using State = UI::RemoteView::State;

    switch (state)
    {
        case State::Starting:
            return "Starting";
        case State::Running:
            return "Running";
        case State::Unresponsive:
            return "Unresponsive";
        case State::Ended:
            return "Ended";
    }

    return {};
}
} // namespace

void EndedCover::paint(UI::Graphics& g)
{
    const auto area = getLocalBounds();

    g.setColour(UI::Color::black(0.65f));
    g.fillRect(area);

    g.setColour(getHostTheme().get(UI::ThemeKeys::text));
    g.drawText("This panel's process has ended. Press Restart.",
               area,
               UI::Justification::Centred);
}

RemotePane::RemotePane()
    : channelName(makeCommandChannelName())
    , commands(channelName)
{
    commands.onClient = [this](IPC::Messenger& client)
    {
        process = &client;
        client.onDisconnected = [this, connected = &client]
        {
            if (process == connected)
                process = nullptr;
        };
    };

    addChildComponent(cover);
    restart();
}

void RemotePane::resized()
{
    view->setBounds(getLocalBounds());
    cover.setBounds(getLocalBounds());
}

void RemotePane::kill()
{
    view->killProcess();
}

void RemotePane::hang()
{
    if (process != nullptr)
        process->send(hangCommand);
}

void RemotePane::restart()
{
    view.emplace(panelProcessOptions(channelName));
    view->onStateChanged = [this](UI::RemoteView::State) { stateChanged(); };

    addAndMakeVisible(*view);
    cover.toFront();
    resized();
    stateChanged();
}

long RemotePane::getProcessId() const
{
    return view->getProcessId();
}

std::string RemotePane::describeState() const
{
    return nameOf(view->getState());
}

void RemotePane::stateChanged()
{
    cover.setVisible(view->getState() == UI::RemoteView::State::Ended);
    onChange();
}

PanelProcess::PanelProcess(const std::string& channelName)
    : commands(channelName)
{
    client.getHost().setFontPointSize(fontPointSize);

    commands.onMessage = [](const std::string& command)
    {
        if (command == hangCommand)
            Time::sleep(hangDuration);
    };
}
} // namespace RemoteViewDemoDemo
