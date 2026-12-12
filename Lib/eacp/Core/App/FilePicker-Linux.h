#pragma once

// Linux has no native chooser eacp can call without a toolkit, so the pickers
// run zenity (GTK) or, failing that, kdialog (KDE) as a child process. These
// pure helpers build their argument lists and read their answers, so tests can
// check both without a display.

#include "App.h"

namespace eacp::Apps::Detail
{
enum class LinuxDialogTool
{
    zenity,
    kdialog
};

enum class PickerKind
{
    openFile,
    saveFile,
    directory
};

struct PickerRequest
{
    PickerKind kind = PickerKind::directory;
    std::string title {};
    std::string initialDirectory {};
    std::string suggestedName {};
    Vector<std::string> allowedExtensions {};
};

PickerRequest openFileRequest(const FilePickerOptions& options);
PickerRequest saveFileRequest(const FileSaveOptions& options);
PickerRequest directoryRequest(const FilePickerOptions& options);

// The tools in the order they are tried.
Vector<LinuxDialogTool> linuxDialogTools();

// "zenity" or "kdialog", looked up on PATH.
std::string executableName(LinuxDialogTool tool);

// The tool's arguments for `request`, one per argv entry, never through a shell.
Vector<std::string> dialogArguments(LinuxDialogTool tool,
                                    const PickerRequest& request);

// Exit code 0 with a path on stdout is a pick; anything else (1 on cancel, 5 on
// zenity's timeout, -1 on an error, nothing printed) is std::nullopt. Only the
// trailing line break is removed: a path may end in spaces.
std::optional<std::string> parseDialogOutput(int exitCode,
                                             const std::string& output);

// Runs the first tool in linuxDialogTools() found on PATH and blocks until it
// exits. std::nullopt on cancel, or when neither is installed (logged once).
std::optional<std::string> runLinuxDialog(const PickerRequest& request);
} // namespace eacp::Apps::Detail
