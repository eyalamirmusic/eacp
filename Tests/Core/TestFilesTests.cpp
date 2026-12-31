#include "Common.h"

#include <eacp/Core/Utils/Environment.h>
#include <stdexcept>

using namespace nano;

namespace TestFilesTests
{
namespace fs = std::filesystem;
using eacp::FilePath;

bool throwsRuntimeError(const eacp::Callback& action)
{
    try
    {
        action();
    }
    catch (const std::runtime_error&)
    {
        return true;
    }

    return false;
}

auto tStartsEmpty = test("TestFiles/scratchDirectoryStartsEmpty") = []
{
    const auto dir = scratchDirectory("starts-empty");

    check(fs::is_directory(dir));
    check(fs::is_empty(dir));
    check(dir.is_absolute());
};

auto tNeverShared = test("TestFiles/scratchDirectoriesAreNeverShared") = []
{
    const auto first = scratchDirectory("same-name");
    writeTestFile(first / "file.txt", "first");

    const auto second = scratchDirectory("same-name");
    const auto other = scratchDirectory("other-name");

    check(first != second);
    check(first != other);
    check(fs::is_empty(second));
    check(fs::is_empty(other));
};

auto tRemovedWithContents =
    test("TestFiles/scratchDirectoryIsRemovedWithItsContents") = []
{
    auto path = fs::path {};

    {
        const auto dir = scratchDirectory("removed");
        path = dir;
        writeTestFile(dir / "nested" / "file.txt", "x");
        check(fs::exists(path));
    }

    check(!fs::exists(path));
};

auto tMoved = test("TestFiles/movedScratchDirectoryIsRemovedOnce") = []
{
    auto path = fs::path {};

    {
        auto source = scratchDirectory("moved");
        path = source;

        const auto target = ScratchDirectory {std::move(source)};
        check(target == path);
        check(fs::is_directory(path));
    }

    check(!fs::exists(path));
};

auto tNameWithSeparators =
    test("TestFiles/scratchDirectoryNameMayHoldSeparators") = []
{
    const auto dir = scratchDirectory("Suite/case\\part");

    check(fs::is_directory(dir));
    check(FilePath {dir}.parentDirectory() == FilePath::tempDirectory());
};

auto tCannotCreate =
    test("TestFiles/scratchDirectoryThrowsWhenItCannotBeCreated") = []
{
    if constexpr (!eacp::Platform::isLinux())
        return;

    const auto dir = scratchDirectory("not-a-directory");
    const auto file = dir / "file.txt";
    writeTestFile(file, "x");

    const auto temp = eacp::ScopedEnv {"TMPDIR", file.string()};
    check(throwsRuntimeError([] { scratchDirectory("impossible"); }));
};

auto tRoundTrip = test("TestFiles/readsBackWhatWasWritten") = []
{
    const auto dir = scratchDirectory("round-trip");
    const auto contents = std::string {"one\r\ntwo\n\0three", 15};

    writeTestFile(dir / "made" / "for-it" / "file.bin", contents);

    check(readTestFile(dir / "made" / "for-it" / "file.bin") == contents);
    check(readTestFile(dir / "missing.txt").empty());
};
} // namespace TestFilesTests
