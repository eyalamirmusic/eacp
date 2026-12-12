#include "Common.h"

#include <eacp/Core/Utils/TemporaryFile.h>

#include <filesystem>

using namespace nano;
using eacp::File;
using eacp::FilePath;
using eacp::TemporaryFile;

namespace
{
// Declared before any File on it, so the handle closes before the file is
// removed: Windows refuses to delete a file that still has one open.
TemporaryFile writeTempFile(std::string_view contents)
{
    auto temporary = TemporaryFile {".bin"};
    eacp::Files::writeFile(temporary.path(), contents);
    return temporary;
}
} // namespace

auto tSizeAndExistence = test("File/sizeAndExistence") = []
{
    const auto temporary = writeTempFile("hello world");
    auto file = File {temporary.path()};

    check(file.exists());
    check(file.isRegularFile());
    check(file.size() == 11);
};

auto tMissingFile = test("File/missing") = []
{
    const auto missing = TemporaryFile {".bin"};
    auto file = File {missing.path()};

    check(!file.exists());
    check(file.size() == 0);
    check(!file.openForRead());

    auto buffer = eacp::Array<std::uint8_t, 4> {};
    check(file.read(0, buffer) == 0);
};

auto tSequentialRead = test("File/sequentialRead") = []
{
    const auto temporary = writeTempFile("abcdefgh");
    auto file = File {temporary.path()};
    auto buffer = eacp::Array<std::uint8_t, 3> {};

    check(file.read(0, buffer) == 3);
    check(buffer[0] == 'a' && buffer[1] == 'b' && buffer[2] == 'c');

    check(file.read(3, buffer) == 3);
    check(buffer[0] == 'd' && buffer[1] == 'e' && buffer[2] == 'f');
};

auto tSeekBackAndForth = test("File/seekBackAndForth") = []
{
    const auto temporary = writeTempFile("0123456789");
    auto file = File {temporary.path()};
    auto buffer = eacp::Array<std::uint8_t, 4> {};

    check(file.read(6, buffer) == 4);
    check(buffer[0] == '6' && buffer[3] == '9');

    check(file.read(0, eacp::Span<std::uint8_t> {buffer.data(), 2}) == 2);
    check(buffer[0] == '0' && buffer[1] == '1');
};

auto tReadPastEnd = test("File/readPastEnd") = []
{
    const auto temporary = writeTempFile("xyz");
    auto file = File {temporary.path()};
    auto buffer = eacp::Array<std::uint8_t, 8> {};

    check(file.read(0, buffer) == 3);
    check(file.read(3, buffer) == 0);
};

auto tIsUnderRoot = test("File/isUnder") = []
{
    const auto root = TemporaryFile {};
    const auto& dir = root.path();
    const auto inside = dir / "a.bin";
    eacp::Files::writeFile(inside, "x");

    check(File {inside}.isUnder(dir));
    check(File {inside}.isUnder(FilePath::tempDirectory()));

    // A sibling/child directory is not a containing root.
    check(!File {inside}.isUnder(dir / "sub"));

    // Escapes (a path outside the root) are rejected.
    check(!File {root.sibling("eacp-outside.bin")}.isUnder(dir));
};

auto tIsUnderRootWithNamesOutsideTheCodePage =
    test("File/isUnder a folder whose name the ANSI code page cannot spell") = []
{
    auto root = eacp::TemporaryFile {};
    const auto folder = eacp::toStdPath(root.path())
                        / std::filesystem::path {u8"\u65e5\u672c\u8a9e"};
    const auto inside = folder / "kick.wav";
    writeTestFile(inside, "x");

    check(File {inside}.isUnder(root.path()));
    check(!File {root.sibling("elsewhere.wav")}.isUnder(root.path()));
};
