// Apps::openExternalURL and the file openers start xdg-open, so these cases put
// a stub of that name first on PATH: it records its argument and exits, and
// nothing reaches a browser or a file manager.

#include "Common.h"

#include <eacp/Core/App/App.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/FilesPlatform.h>

#include <chrono>
#include <optional>
#include <thread>

#include <sys/stat.h>
#include <unistd.h>

using namespace nano;

namespace OpenUrlLinuxTests
{
struct ScopedPath
{
    explicit ScopedPath(const std::string& value)
        : previous(eacp::getEnv("PATH"))
    {
        eacp::setEnv("PATH", value);
    }

    ~ScopedPath()
    {
        if (previous.has_value())
            eacp::setEnv("PATH", *previous);
        else
            eacp::unsetEnv("PATH");
    }

    ScopedPath(const ScopedPath&) = delete;
    ScopedPath& operator=(const ScopedPath&) = delete;

    std::optional<std::string> previous;
};

std::filesystem::path writeStubXdgOpen(const std::filesystem::path& dir)
{
    auto stub = dir / "xdg-open";
    auto log = dir / "calls.txt";

    writeTestFile(stub,
                  "#!/bin/sh\nprintf '%s\\n' \"$1\" >> '" + log.string() + "'\n");
    ::chmod(stub.c_str(), 0755);

    return log;
}

std::vector<std::string> recordedCalls(const std::filesystem::path& log)
{
    auto lines = std::vector<std::string> {};
    auto in = std::ifstream {log};

    for (auto line = std::string {}; std::getline(in, line);)
        lines.push_back(line);

    return lines;
}

struct ChildState
{
    int count = 0;
    int zombies = 0;
};

// Every process whose parent is this one and whose name is xdg-open, read from
// /proc/<pid>/stat: "pid (comm) state ppid ...", with comm up to the last ')'.
ChildState xdgOpenChildren()
{
    auto result = ChildState {};
    auto self = static_cast<int>(::getpid());
    auto ec = std::error_code {};

    for (const auto& entry: std::filesystem::directory_iterator {"/proc", ec})
    {
        auto in = std::ifstream {entry.path() / "stat"};
        auto stat = std::string {};

        if (!std::getline(in, stat))
            continue;

        auto open = stat.find('(');
        auto close = stat.rfind(')');

        if (open == std::string::npos || close == std::string::npos
            || close + 4 > stat.size())
            continue;

        auto name = stat.substr(open + 1, close - open - 1);
        auto state = stat[close + 2];
        auto parent = std::atoi(stat.c_str() + close + 4);

        if (name != "xdg-open" || parent != self)
            continue;

        ++result.count;

        if (state == 'Z')
            ++result.zombies;
    }

    return result;
}

template <typename Condition>
bool waitFor(Condition condition)
{
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds {5};

    while (!condition())
    {
        if (std::chrono::steady_clock::now() > deadline)
            return false;

        std::this_thread::sleep_for(std::chrono::milliseconds {10});
    }

    return true;
}

auto tOpenUrlLeavesNoZombies =
    test("OpenUrlLinux/openExternalURLLeavesNoZombies") = []
{
    auto dir = scratchDirectory("open-url-zombies");
    auto log = writeStubXdgOpen(dir);
    auto url = std::string {"https://example.com/a b?x=1&y=$(id);'"};
    constexpr auto calls = 3;

    {
        auto path = ScopedPath {dir.string()};

        for (auto index = 0; index < calls; ++index)
            eacp::Apps::openExternalURL(url);
    }

    check(waitFor([&] { return recordedCalls(log).size() == calls; }));

    for (const auto& call: recordedCalls(log))
        check(call == url);

    waitFor([] { return xdgOpenChildren().count == 0; });

    auto children = xdgOpenChildren();
    check(children.zombies == 0);
    check(children.count == 0);

    std::filesystem::remove_all(dir);
};

auto tOpenFileLeavesNoZombies =
    test("OpenUrlLinux/openWithSystemLeavesNoZombies") = []
{
    auto dir = scratchDirectory("open-file-zombies");
    auto log = writeStubXdgOpen(dir);

    {
        auto path = ScopedPath {dir.string()};
        check(eacp::Files::openWithSystem(eacp::FilePath {dir}));
    }

    check(waitFor([&] { return recordedCalls(log).size() == 1; }));
    waitFor([] { return xdgOpenChildren().count == 0; });
    check(xdgOpenChildren().count == 0);

    std::filesystem::remove_all(dir);
};

auto tOpenUrlHelperLaunches =
    test("OpenUrlLinux/helperAnswersWhetherItLaunched") = []
{
    auto dir = scratchDirectory("open-url-helper");
    auto empty = dir / "empty";
    std::filesystem::create_directories(empty);
    auto log = writeStubXdgOpen(dir);

    {
        auto path = ScopedPath {empty.string()};
        check(!eacp::Detail::openUrlWithSystem("https://example.com"));
    }

    {
        auto path = ScopedPath {dir.string()};
        check(!eacp::Detail::openUrlWithSystem(""));
        check(eacp::Detail::openUrlWithSystem("https://example.com"));
    }

    check(waitFor([&] { return recordedCalls(log).size() == 1; }));
    check(recordedCalls(log) == std::vector<std::string> {"https://example.com"});

    waitFor([] { return xdgOpenChildren().count == 0; });
    check(xdgOpenChildren().count == 0);

    std::filesystem::remove_all(dir);
};
} // namespace OpenUrlLinuxTests
