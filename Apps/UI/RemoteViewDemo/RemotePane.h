#pragma once

#include "DemoPanel.h"

#include <eacp/Network/IPC/Messenger.h>
#include <eacp/UI/Remote/RemoteView.h>
#include <eacp/UI/Remote/RemoteViewClient.h>

#include <functional>
#include <optional>
#include <string>

namespace RemoteViewDemoDemo
{
// Drawn by the host over the last frame of a process that has ended.
struct EndedCover final : UI::Component
{
    void paint(UI::Graphics& g) override;
};

// A RemoteView onto a PanelProcess, and what the window's buttons do to it.
struct RemotePane final : UI::Component
{
    RemotePane();

    void resized() override;

    void kill();
    void hang();
    void restart();

    long getProcessId() const;
    std::string describeState() const;

    // The process, or its state, is another one.
    Callback onChange = [] {};

private:
    void stateChanged();

    std::string channelName;
    IPC::MessageServer commands;
    IPC::Messenger* process = nullptr;

    std::optional<UI::RemoteView> view;
    EndedCover cover;
};

// The other process: the same executable, showing one DemoPanel.
struct PanelProcess
{
    explicit PanelProcess(const std::string& channelName);

    DemoPanel panel;
    UI::RemoteViewClient client {panel};
    IPC::Messenger commands;
};
} // namespace RemoteViewDemoDemo
