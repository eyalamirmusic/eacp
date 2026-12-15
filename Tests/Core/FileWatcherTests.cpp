#include "Common.h"
#include "WatcherChangeLog.h"

#include <optional>

using namespace nano;

namespace FileWatcherTests
{
using eacp::FilePath;
using eacp::TemporaryFile;
using eacp::Vector;
using eacp::Files::FileWatcher;
using eacp::Files::FileWatcherOptions;
using eacp::Files::writeFile;
using eacp::Threads::runEventLoopUntil;
using eacp::Time::MS;

FileWatcherOptions fastOptions()
{
    auto options = FileWatcherOptions {};
    options.pollInterval = MS {20};
    options.settle = MS {50};
    return options;
}

auto tModifiedFileFiresOnce =
    test("FileWatcher/modifiedFileFiresOnceAfterSettling") = []
{
    auto dir = TemporaryFile {};
    auto file = dir.path() / "source.cpp";
    writeFile(file, "a");

    auto log = WatcherChangeLog {};
    auto watcher = FileWatcher {{dir.path()}, log.recorder(), fastOptions()};

    writeFile(file, "abc");

    check(log.waitForCalls(1));
    pumpFor(MS {300});

    check(log.calls.size() == 1);
    check(log.calls[0].size() == 1);
    check(log.calls[0][0] == file);
};

struct CoalesceAttempt
{
    bool secondWriteInsideTheWindow = false;
    bool coalesced = false;
};

// The watcher measures its quiet time from a scan made after the first write
// returned, and scans only while the pump runs, so a second write started less
// than the settle time after that is inside the window. A loaded runner can
// stall the pump between the writes for hundreds of milliseconds; an attempt
// stalled past the settle time tests nothing, and is made again.
CoalesceAttempt writeTwiceInsideTheSettleWindow()
{
    auto dir = TemporaryFile {};
    auto first = dir.path() / "first.cpp";
    auto second = dir.path() / "second.cpp";
    writeFile(first, "a");
    writeFile(second, "a");

    auto options = fastOptions();
    options.settle = MS {1000};

    auto log = WatcherChangeLog {};
    auto watcher = FileWatcher {{dir.path()}, log.recorder(), options};

    writeFile(first, "abc");
    auto sinceFirstWrite = eacp::Time::Stopwatch {};
    pumpFor(MS {60});

    auto attempt = CoalesceAttempt {};
    attempt.secondWriteInsideTheWindow =
        sinceFirstWrite.elapsedMilliseconds() < (double) options.settle.count;

    writeFile(second, "abcdef");

    if (!log.waitForCalls(1))
        return attempt;

    pumpFor(MS {500});

    attempt.coalesced = log.calls.size() == 1 && log.calls[0].size() == 2
                        && log.calls[0].contains(first)
                        && log.calls[0].contains(second);
    return attempt;
}

auto tWritesCoalesce = test("FileWatcher/writesInsideTheSettleWindowCoalesce") = []
{
    for (auto attempts = 0; attempts < 5; ++attempts)
    {
        auto attempt = writeTwiceInsideTheSettleWindow();

        if (attempt.secondWriteInsideTheWindow)
        {
            check(attempt.coalesced);
            return;
        }
    }

    check(false);
};

auto tPatternFilters = test("FileWatcher/filesNotMatchingThePatternAreIgnored") = []
{
    auto dir = TemporaryFile {};
    auto source = dir.path() / "main.cpp";
    auto other = dir.path() / "notes.txt";

    auto options = fastOptions();
    options.pattern = "*.cpp;*.h";

    auto log = WatcherChangeLog {};
    auto watcher = FileWatcher {{dir.path()}, log.recorder(), options};

    writeFile(other, "ignored");
    pumpFor(MS {300});
    check(log.calls.empty());

    writeFile(source, "int main() {}");

    check(log.waitForCalls(1));
    check(log.calls[0].size() == 1);
    check(log.calls[0][0] == source);
};

auto tCreatedAndRemoved = test("FileWatcher/createdAndRemovedFilesAreReported") = []
{
    auto dir = TemporaryFile {};
    auto doomed = dir.path() / "nested/doomed.h";
    auto created = dir.path() / "nested/created.h";
    writeFile(doomed, "x");

    auto log = WatcherChangeLog {};
    auto watcher = FileWatcher {{dir.path()}, log.recorder(), fastOptions()};

    eacp::Files::removeFile(doomed);
    writeFile(created, "yy");

    check(log.waitForCalls(1));
    pumpFor(MS {200});

    check(log.calls.size() == 1);
    check(log.calls[0].size() == 2);
    check(log.calls[0].contains(doomed));
    check(log.calls[0].contains(created));
};

auto tSingleFile = test("FileWatcher/watchesASingleFilePath") = []
{
    auto dir = TemporaryFile {};
    auto watched = dir.path() / "watched.txt";
    auto sibling = dir.path() / "sibling.txt";

    auto log = WatcherChangeLog {};
    auto watcher = FileWatcher {{watched}, log.recorder(), fastOptions()};

    check(watcher.getPaths().size() == 1);
    check(watcher.getPaths()[0] == watched);

    writeFile(sibling, "not watched");
    writeFile(watched, "appeared");

    check(log.waitForCalls(1));
    check(log.calls[0].size() == 1);
    check(log.calls[0][0] == watched);

    writeFile(watched, "modified again");

    check(log.waitForCalls(2));
    check(log.calls[1].size() == 1);
    check(log.calls[1][0] == watched);
};

auto tDestroyStops = test("FileWatcher/destroyingTheWatcherStopsCallbacks") = []
{
    auto dir = TemporaryFile {};
    auto file = dir.path() / "source.cpp";
    writeFile(file, "a");

    auto options = fastOptions();
    options.settle = MS {250};

    auto log = WatcherChangeLog {};
    auto watcher = std::optional<FileWatcher> {};
    watcher.emplace(Vector<FilePath> {dir.path()}, log.recorder(), options);

    writeFile(file, "abcd");

    auto destroyed = false;
    auto callsAtDestruction = 0;
    auto destroy = [&]
    {
        callsAtDestruction = log.calls.size();
        watcher.reset();
        destroyed = true;
    };
    eacp::Threads::callAfter(MS {30}, destroy);

    check(runEventLoopUntil([&] { return destroyed; }, MS {5000}));

    writeFile(file, "abcdefgh");
    pumpFor(MS {options.settle.count + 250});

    check(log.calls.size() == callsAtDestruction);
};
} // namespace FileWatcherTests
