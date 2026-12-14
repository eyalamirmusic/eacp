// The pickers run zenity or kdialog, so the cases that call them put stubs of
// those names first on PATH: each records its arguments, prints an answer and
// exits, and no dialog appears.

#include "Common.h"

#include <eacp/Core/App/FilePicker-Linux.h>
#include <eacp/Core/Threads/ThreadUtils.h>
#include <eacp/Core/Utils/Environment.h>

#include <algorithm>
#include <optional>

#include <sys/stat.h>

using namespace nano;

namespace FilePickerLinuxTests
{
using eacp::ScopedEnv;
using eacp::Apps::Detail::dialogArguments;
using eacp::Apps::Detail::LinuxDialogTool;
using eacp::Apps::Detail::parseDialogOutput;
using eacp::Apps::Detail::parseDialogPaths;
using eacp::Apps::Detail::PickerKind;
using eacp::Apps::Detail::PickerRequest;

using Arguments = std::vector<std::string>;

Arguments argumentsFor(LinuxDialogTool tool, const PickerRequest& request)
{
    auto arguments = dialogArguments(tool, request);
    return {arguments.begin(), arguments.end()};
}

// A stub `name` in `dir` that writes each argument to `<name>.log`, one a
// line, then prints `answer` and exits with `exitCode`.
std::filesystem::path writeStubDialog(const std::filesystem::path& dir,
                                      const std::string& name,
                                      const std::string& answer,
                                      int exitCode = 0)
{
    auto stub = dir / name;
    auto log = dir / (name + ".log");

    writeTestFile(stub,
                  "#!/bin/sh\nfor a in \"$@\"; do printf '%s\\n' \"$a\" >> '"
                      + log.string() + "'; done\nprintf '%s\\n' '" + answer
                      + "'\nexit " + std::to_string(exitCode) + "\n");
    ::chmod(stub.c_str(), 0755);

    return log;
}

Arguments recordedArguments(const std::filesystem::path& log)
{
    auto lines = Arguments {};

    eacp::Strings::forEachLine(
        readTestFile(log), [&](std::string_view line) { lines.emplace_back(line); });

    return lines;
}

const auto pickedFolder = std::string {"/home/me/Doom 3 (GOG) $x"};

auto tZenityDirectory = test("FilePickerLinux/zenityDirectoryArguments") = []
{
    auto request = PickerRequest {.kind = PickerKind::directory,
                                  .title = "Choose your Doom 3 folder",
                                  .initialDirectory = "/home/me/Games"};

    check(argumentsFor(LinuxDialogTool::zenity, request)
          == Arguments {"--file-selection",
                        "--directory",
                        "--title=Choose your Doom 3 folder",
                        "--filename=/home/me/Games/"});
};

auto tZenityBare = test("FilePickerLinux/zenityOmitsWhatIsNotGiven") = []
{
    check(argumentsFor(LinuxDialogTool::zenity, {.kind = PickerKind::directory})
          == Arguments {"--file-selection", "--directory"});
};

auto tZenityOpen = test("FilePickerLinux/zenityOpenFileFiltersExtensions") = []
{
    auto request = PickerRequest {.kind = PickerKind::openFile,
                                  .initialDirectory = "/data/",
                                  .allowedExtensions = {"wav", "flac"}};

    check(argumentsFor(LinuxDialogTool::zenity, request)
          == Arguments {"--file-selection",
                        "--filename=/data/",
                        "--file-filter=*.wav *.flac"});
};

auto tZenitySave = test("FilePickerLinux/zenitySaveStartsAtTheSuggestedName") = []
{
    auto request = PickerRequest {.kind = PickerKind::saveFile,
                                  .initialDirectory = "/data",
                                  .suggestedName = "take 1.wav"};

    check(argumentsFor(LinuxDialogTool::zenity, request)
          == Arguments {"--file-selection",
                        "--save",
                        "--confirm-overwrite",
                        "--filename=/data/take 1.wav"});
};

auto tKdialogDirectory = test("FilePickerLinux/kdialogDirectoryArguments") = []
{
    auto request = PickerRequest {.kind = PickerKind::directory,
                                  .title = "Pick",
                                  .initialDirectory = "/home/me"};

    check(argumentsFor(LinuxDialogTool::kdialog, request)
          == Arguments {"--getexistingdirectory", "/home/me/", "--title", "Pick"});
};

auto tKdialogOpen = test("FilePickerLinux/kdialogFilterFollowsTheStartFolder") = []
{
    auto request =
        PickerRequest {.kind = PickerKind::openFile, .allowedExtensions = {"pk4"}};

    check(argumentsFor(LinuxDialogTool::kdialog, request)
          == Arguments {"--getopenfilename", ".", "*.pk4"});
};

auto tKdialogSave = test("FilePickerLinux/kdialogSaveArguments") = []
{
    auto request = PickerRequest {.kind = PickerKind::saveFile,
                                  .initialDirectory = "/data",
                                  .suggestedName = "a.txt"};

    check(argumentsFor(LinuxDialogTool::kdialog, request)
          == Arguments {"--getsavefilename", "/data/a.txt"});
};

auto tZenityMultiple = test("FilePickerLinux/zenityMultipleIsOnePathALine") = []
{
    auto request = PickerRequest {.kind = PickerKind::openFile,
                                  .allowedExtensions = {"png"},
                                  .allowMultiple = true};

    check(argumentsFor(LinuxDialogTool::zenity, request)
          == Arguments {"--file-selection",
                        "--multiple",
                        "--separator=\n",
                        "--file-filter=*.png"});
};

auto tKdialogMultiple = test("FilePickerLinux/kdialogMultipleSeparatesOutput") = []
{
    auto request = PickerRequest {.kind = PickerKind::openFile,
                                  .allowedExtensions = {"png"},
                                  .allowMultiple = true};

    check(argumentsFor(LinuxDialogTool::kdialog, request)
          == Arguments {
              "--getopenfilename", ".", "*.png", "--multiple", "--separate-output"});
};

auto tMultipleOnlyOpens = test("FilePickerLinux/multipleIsOnlyForOpeningFiles") = []
{
    auto request =
        PickerRequest {.kind = PickerKind::directory, .allowMultiple = true};

    check(argumentsFor(LinuxDialogTool::zenity, request)
          == Arguments {"--file-selection", "--directory"});
    check(argumentsFor(LinuxDialogTool::kdialog, request)
          == Arguments {"--getexistingdirectory", "."});
};

auto tParsePaths = test("FilePickerLinux/parsePathsIsEachNonEmptyLine") = []
{
    using Paths = eacp::Vector<std::string>;

    check(parseDialogPaths(0, "/a b.png\n/c.mov \r\n\n/d\n")
          == Paths {"/a b.png", "/c.mov ", "/d"});
    check(parseDialogPaths(0, "/only") == Paths {"/only"});
    check(parseDialogPaths(0, "").empty());
    check(parseDialogPaths(1, "/a\n/b\n").empty());
};

auto tParse = test("FilePickerLinux/parseTrimsOnlyTheLineBreak") = []
{
    check(parseDialogOutput(0, "/home/me/Doom 3\n")
          == std::optional<std::string> {"/home/me/Doom 3"});
    check(parseDialogOutput(0, "/tmp/ends in space \r\n")
          == std::optional<std::string> {"/tmp/ends in space "});
    check(parseDialogOutput(0, "/no/newline")
          == std::optional<std::string> {"/no/newline"});
};

auto tParseCancel = test("FilePickerLinux/parseCancelAndEmptyAreNullopt") = []
{
    check(!parseDialogOutput(1, "").has_value());
    check(!parseDialogOutput(1, "/home/me\n").has_value());
    check(!parseDialogOutput(5, "/home/me\n").has_value());
    check(!parseDialogOutput(-1, "").has_value());
    check(!parseDialogOutput(0, "\n").has_value());
    check(!parseDialogOutput(0, "").has_value());
};

auto tRunsZenity = test("FilePickerLinux/chooseDirectoryRunsZenity") = []
{
    auto dir = scratchDirectory("file-picker-zenity");
    auto zenityLog = writeStubDialog(dir, "zenity", pickedFolder);
    auto kdialogLog = writeStubDialog(dir, "kdialog", "/wrong");
    auto home = ScopedEnv {"HOME", "/home/me"};
    auto path = ScopedEnv {"PATH", dir.string()};

    check(eacp::Apps::chooseDirectory()
          == std::optional<std::string> {pickedFolder});
    check(recordedArguments(zenityLog)
          == Arguments {"--file-selection", "--directory", "--filename=/home/me/"});
    check(!std::filesystem::exists(kdialogLog), "kdialog is only the fallback");
};

auto tFallsBack = test("FilePickerLinux/kdialogWhenThereIsNoZenity") = []
{
    auto dir = scratchDirectory("file-picker-kdialog");
    auto log = writeStubDialog(dir, "kdialog", "/home/me/\"quoted\" name");
    auto path = ScopedEnv {"PATH", dir.string()};

    auto options = eacp::Apps::FilePickerOptions {};
    options.title = "Open";
    options.initialDirectory = "/srv";
    options.allowedExtensions = {"txt"};

    check(eacp::Apps::chooseFile(options)
          == std::optional<std::string> {"/home/me/\"quoted\" name"});
    check(recordedArguments(log)
          == Arguments {"--getopenfilename", "/srv/", "*.txt", "--title", "Open"});
};

auto tRunsMultiple = test("FilePickerLinux/chooseFilesReturnsEveryPath") = []
{
    auto dir = scratchDirectory("file-picker-multiple");
    auto log = writeStubDialog(dir, "zenity", "/home/me/a.png\n/home/me/b c.png");
    auto home = ScopedEnv {"HOME", "/home/me"};
    auto path = ScopedEnv {"PATH", dir.string()};

    auto options = eacp::Apps::FilePickerOptions {};
    options.allowMultiple = true;

    check(eacp::Apps::chooseFiles(options)
          == eacp::Vector<std::string> {"/home/me/a.png", "/home/me/b c.png"});

    auto arguments = recordedArguments(log);
    check(std::find(arguments.begin(), arguments.end(), "--multiple")
          != arguments.end());
};

auto tSingleOfSeveral = test("FilePickerLinux/chooseFileNeverAsksForSeveral") = []
{
    auto dir = scratchDirectory("file-picker-single");
    auto log = writeStubDialog(dir, "zenity", "/home/me/a.png");
    auto path = ScopedEnv {"PATH", dir.string()};

    auto options = eacp::Apps::FilePickerOptions {};
    options.allowMultiple = true;

    check(eacp::Apps::chooseFile(options)
          == std::optional<std::string> {"/home/me/a.png"});

    auto arguments = recordedArguments(log);
    check(std::find(arguments.begin(), arguments.end(), "--multiple")
          == arguments.end());
};

auto tCancel = test("FilePickerLinux/cancelIsNullopt") = []
{
    auto dir = scratchDirectory("file-picker-cancel");
    writeStubDialog(dir, "zenity", "", 1);
    auto path = ScopedEnv {"PATH", dir.string()};

    check(!eacp::Apps::chooseSaveFile({}).has_value());
};

auto tNoTool = test("FilePickerLinux/noToolIsNullopt") = []
{
    auto dir = scratchDirectory("file-picker-none");
    auto path = ScopedEnv {"PATH", dir.string()};

    check(!eacp::Apps::chooseDirectory().has_value());
};

auto tAsync = test("FilePickerLinux/asyncAnswersOnTheMainThread") = []
{
    auto dir = scratchDirectory("file-picker-async");
    auto log = writeStubDialog(dir, "zenity", pickedFolder);
    auto path = ScopedEnv {"PATH", dir.string()};

    auto answers = std::vector<std::optional<std::string>> {};
    auto onMainThread = false;

    auto options = eacp::Apps::FilePickerOptions {};
    options.title = "Choose your Doom 3 folder";
    options.initialDirectory = "/opt/games";

    auto record = [&](const std::optional<std::string>& chosen)
    {
        onMainThread = eacp::Threads::isMainThread();
        answers.push_back(chosen);
    };

    eacp::Apps::chooseDirectoryAsync(options, record);

    eacp::Threads::runEventLoopUntil([&] { return !answers.empty(); },
                                     eacp::Time::MS {5000});

    check(answers.size() == 1);
    check(onMainThread);

    if (!answers.empty())
        check(answers.front() == std::optional<std::string> {pickedFolder});

    check(recordedArguments(log)
          == Arguments {"--file-selection",
                        "--directory",
                        "--title=Choose your Doom 3 folder",
                        "--filename=/opt/games/"});
};
} // namespace FilePickerLinuxTests
