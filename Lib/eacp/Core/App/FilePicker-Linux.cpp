#include "FilePicker-Linux.h"

#include "../Process/Process.h"
#include "../Threads/EventLoop.h"
#include "../Threads/Thread.h"
#include "../Utils/FilePath.h"
#include "../Utils/Logging.h"
#include "../Utils/Strings.h"

namespace eacp::Apps
{
namespace Detail
{
namespace
{
std::string withTrailingSlash(std::string directory)
{
    if (!directory.empty() && !directory.ends_with('/'))
        directory += '/';

    return directory;
}

// Where the dialog opens: the folder, plus the suggested name when saving.
std::string startPath(const PickerRequest& request)
{
    auto path = withTrailingSlash(request.initialDirectory);

    if (request.kind == PickerKind::saveFile)
        path += request.suggestedName;

    return path;
}

// "*.wav *.mp3", the one pattern list both tools take.
std::string extensionPatterns(const Vector<std::string>& extensions)
{
    auto patterns = Vector<std::string> {};

    for (const auto& extension: extensions)
        patterns.add("*." + extension);

    return Strings::join(patterns, " ");
}

bool hasFilter(const PickerRequest& request)
{
    return request.kind != PickerKind::directory
           && !request.allowedExtensions.empty();
}

Vector<std::string> zenityArguments(const PickerRequest& request)
{
    auto arguments = Vector<std::string> {"--file-selection"};

    if (request.kind == PickerKind::directory)
        arguments.add("--directory");

    if (request.kind == PickerKind::saveFile)
    {
        arguments.add("--save");
        arguments.add("--confirm-overwrite");
    }

    if (!request.title.empty())
        arguments.add("--title=" + request.title);

    if (auto start = startPath(request); !start.empty())
        arguments.add("--filename=" + start);

    if (hasFilter(request))
        arguments.add("--file-filter="
                      + extensionPatterns(request.allowedExtensions));

    return arguments;
}

std::string kdialogMode(PickerKind kind)
{
    switch (kind)
    {
        case PickerKind::openFile:
            return "--getopenfilename";
        case PickerKind::saveFile:
            return "--getsavefilename";
        case PickerKind::directory:
            break;
    }

    return "--getexistingdirectory";
}

// kdialog's start folder is positional, and comes before the filter, so it is
// always given: "." (the working directory) when there is none.
Vector<std::string> kdialogArguments(const PickerRequest& request)
{
    auto start = startPath(request);
    auto arguments =
        Vector<std::string> {kdialogMode(request.kind), start.empty() ? "." : start};

    if (hasFilter(request))
        arguments.add(extensionPatterns(request.allowedExtensions));

    if (!request.title.empty())
    {
        arguments.add("--title");
        arguments.add(request.title);
    }

    return arguments;
}

// The home folder when the caller names none: a GUI app's working directory
// is rarely somewhere the user wants to start.
PickerRequest withStartingDirectory(PickerRequest request)
{
    if (request.initialDirectory.empty())
        request.initialDirectory = FilePath::homeDirectory().str();

    return request;
}

// std::nullopt when the tool is not on PATH, else what it answered.
std::optional<std::optional<std::string>> tryDialog(LinuxDialogTool tool,
                                                    const PickerRequest& request)
{
    auto options = Processes::ProcessOptions {};
    options.executable = executableName(tool);
    options.arguments = dialogArguments(tool, request);

    auto dialog = Processes::Process {std::move(options)};

    // launched() also answers true when posix_spawn found nothing to run.
    if (dialog.id() <= 0)
        return std::nullopt;

    dialog.closeInput();
    auto exitCode = dialog.wait();

    return parseDialogOutput(exitCode, dialog.output());
}
} // namespace

PickerRequest openFileRequest(const FilePickerOptions& options)
{
    return {.kind = PickerKind::openFile,
            .title = options.title,
            .initialDirectory = options.initialDirectory,
            .allowedExtensions = options.allowedExtensions};
}

PickerRequest saveFileRequest(const FileSaveOptions& options)
{
    return {.kind = PickerKind::saveFile,
            .title = options.title,
            .initialDirectory = options.initialDirectory,
            .suggestedName = options.suggestedName,
            .allowedExtensions = options.allowedExtensions};
}

PickerRequest directoryRequest(const FilePickerOptions& options)
{
    return {.kind = PickerKind::directory,
            .title = options.title,
            .initialDirectory = options.initialDirectory};
}

Vector<LinuxDialogTool> linuxDialogTools()
{
    return {LinuxDialogTool::zenity, LinuxDialogTool::kdialog};
}

std::string executableName(LinuxDialogTool tool)
{
    return tool == LinuxDialogTool::zenity ? "zenity" : "kdialog";
}

Vector<std::string> dialogArguments(LinuxDialogTool tool,
                                    const PickerRequest& request)
{
    if (tool == LinuxDialogTool::zenity)
        return zenityArguments(request);

    return kdialogArguments(request);
}

std::optional<std::string> parseDialogOutput(int exitCode, const std::string& output)
{
    if (exitCode != 0)
        return std::nullopt;

    auto path = std::string_view {output};

    while (path.ends_with('\n') || path.ends_with('\r'))
        path.remove_suffix(1);

    if (path.empty())
        return std::nullopt;

    return std::string {path};
}

std::optional<std::string> runLinuxDialog(const PickerRequest& request)
{
    auto startingHere = withStartingDirectory(request);

    for (auto tool: linuxDialogTools())
        if (auto answer = tryDialog(tool, startingHere))
            return *answer;

    LOG_ONCE("eacp: no file chooser, since neither zenity nor kdialog is on PATH");
    return std::nullopt;
}
} // namespace Detail

namespace
{
// The dialog is a child process, so the UI thread needn't wait for it: a
// thread of its own does, and hands the answer back through the event loop.
// Not joined at shutdown, since the user may leave the dialog up for ever.
void runDialogInBackground(Detail::PickerRequest request,
                           FileChosenCallback onChosen)
{
    Threads::launch(
        [request = std::move(request), notifyChosen = std::move(onChosen)]
        {
            auto chosen = Detail::runLinuxDialog(request);
            Threads::callAsync([notifyChosen, chosen] { notifyChosen(chosen); });
        },
        {.name = "File Chooser", .joinAtShutdown = false});
}
} // namespace

std::optional<std::string> chooseFile(const FilePickerOptions& options)
{
    return Detail::runLinuxDialog(Detail::openFileRequest(options));
}

std::optional<std::string> chooseSaveFile(const FileSaveOptions& options)
{
    return Detail::runLinuxDialog(Detail::saveFileRequest(options));
}

std::optional<std::string> chooseDirectory()
{
    return Detail::runLinuxDialog(Detail::directoryRequest({}));
}

void chooseFileAsync(const FilePickerOptions& options, FileChosenCallback onChosen)
{
    runDialogInBackground(Detail::openFileRequest(options), std::move(onChosen));
}

void chooseSaveFileAsync(const FileSaveOptions& options, FileChosenCallback onChosen)
{
    runDialogInBackground(Detail::saveFileRequest(options), std::move(onChosen));
}

void chooseDirectoryAsync(const FilePickerOptions& options,
                          FileChosenCallback onChosen)
{
    runDialogInBackground(Detail::directoryRequest(options), std::move(onChosen));
}
} // namespace eacp::Apps
