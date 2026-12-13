// Desktop Linux's alert runs zenity or kdialog, so these put stubs of those
// names first on PATH: each records its arguments, prints an answer and exits,
// and no dialog appears. The dialog is called directly, below the queue, so
// the answer comes from the thread that waited for the child.
#include "Common.h"

#include <eacp/Core/App/Alert.h>
#include <eacp/Core/Utils/Environment.h>

#include <atomic>
#include <sys/stat.h>

using namespace nano;

namespace AlertLinuxTests
{
using eacp::ScopedEnv;
using eacp::Apps::AlertOptions;
using Arguments = std::vector<std::string>;

std::filesystem::path writeStubAlert(const std::filesystem::path& dir,
                                     const std::string& name,
                                     const std::string& answer,
                                     int exitCode)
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

Arguments recordedAlertArguments(const std::filesystem::path& log)
{
    auto lines = Arguments {};
    eacp::Strings::forEachLine(
        readTestFile(log), [&](std::string_view line) { lines.emplace_back(line); });
    return lines;
}

AlertOptions unsavedChanges()
{
    auto options = AlertOptions {};
    options.title = "Unsaved changes";
    options.message = "Save the document before closing?";
    options.icon = eacp::Apps::AlertIcon::warning;
    // No quote in a label: the stub prints its answer inside single quotes.
    options.buttons = {"Save", "Discard", "Cancel"};
    options.cancelButton = 2;
    return eacp::Apps::Detail::resolveAlertOptions(options);
}

// The button the dialog answered, or -1 when it did not within five seconds.
int answerOfNativeAlert(const AlertOptions& options)
{
    auto answer = std::make_shared<std::atomic<int>>(-1);

    eacp::Apps::Detail::showNativeAlert(
        options, [answer](int button) { answer->store(button); });

    eacp::Threads::runEventLoopUntil([&] { return answer->load() >= 0; },
                                     eacp::Time::MS {5000});
    return answer->load();
}

auto tZenityButton = test("AlertLinux/zenityExtraButtonIsAnswered") = []
{
    auto dir = scratchDirectory("alert-zenity");
    auto log = writeStubAlert(dir, "zenity", "Discard", 1);
    auto kdialogLog = writeStubAlert(dir, "kdialog", "", 0);
    auto path = ScopedEnv {"PATH", dir.string()};

    auto options = unsavedChanges();
    check(answerOfNativeAlert(options) == 1);

    auto expected = eacp::Apps::Detail::zenityAlertArguments(options);
    check(recordedAlertArguments(log)
          == Arguments {expected.begin(), expected.end()});
    check(!std::filesystem::exists(kdialogLog), "kdialog is only the fallback");
};

auto tZenityOk = test("AlertLinux/zenityOkIsTheFirstButton") = []
{
    auto dir = scratchDirectory("alert-zenity-ok");
    writeStubAlert(dir, "zenity", "", 0);
    auto path = ScopedEnv {"PATH", dir.string()};

    check(answerOfNativeAlert(unsavedChanges()) == 0);
};

auto tZenityClosed = test("AlertLinux/zenityClosedIsUnanswered") = []
{
    auto dir = scratchDirectory("alert-zenity-closed");
    writeStubAlert(dir, "zenity", "", 1);
    auto path = ScopedEnv {"PATH", dir.string()};

    check(answerOfNativeAlert(unsavedChanges()) == 2);
};

auto tKdialog = test("AlertLinux/kdialogWhenThereIsNoZenity") = []
{
    auto dir = scratchDirectory("alert-kdialog");
    auto log = writeStubAlert(dir, "kdialog", "", 1);
    auto path = ScopedEnv {"PATH", dir.string()};

    auto options = unsavedChanges();
    check(answerOfNativeAlert(options) == 1);

    auto expected = *eacp::Apps::Detail::kdialogAlertArguments(options);
    check(recordedAlertArguments(log)
          == Arguments {expected.begin(), expected.end()});
};

auto tNoTool = test("AlertLinux/noToolIsUnanswered") = []
{
    auto dir = scratchDirectory("alert-none");
    auto path = ScopedEnv {"PATH", dir.string()};

    check(answerOfNativeAlert(unsavedChanges()) == 2);
};
} // namespace AlertLinuxTests
