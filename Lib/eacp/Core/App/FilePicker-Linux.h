#pragma once

#include "FilePicker.h"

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
    bool allowMultiple = false;
};

PickerRequest openFileRequest(const FilePickerOptions& options);
PickerRequest saveFileRequest(const FileSaveOptions& options);
PickerRequest directoryRequest(const FilePickerOptions& options);

// In the order they are tried.
Vector<LinuxDialogTool> linuxDialogTools();

std::string executableName(LinuxDialogTool tool);

Vector<std::string> dialogArguments(LinuxDialogTool tool,
                                    const PickerRequest& request);

std::optional<std::string> parseDialogOutput(int exitCode,
                                             const std::string& output);
Vector<std::string> parseDialogPaths(int exitCode, const std::string& output);

// Blocks until the tool exits.
std::optional<std::string> runLinuxDialog(const PickerRequest& request);
Vector<std::string> runLinuxFilesDialog(const PickerRequest& request);
} // namespace eacp::Apps::Detail
