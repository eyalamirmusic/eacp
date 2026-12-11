#include "FilesIsWithin.h"

using namespace nano;

namespace FilesIsWithinTests
{
using eacp::FilePath;

auto tBelow = test("Files/isWithin a path below the directory") = []
{
    auto sandbox = IsWithinSandbox {};

    checkWithin(sandbox.dir() / "Sub" / "file.txt", sandbox.dir());
    checkWithin(sandbox.dir() / "Sub", sandbox.dir());
    checkWithin(sandbox.dir() / "Missing" / "deeper.txt", sandbox.dir());
};

auto tItself = test("Files/isWithin the directory itself") = []
{
    auto sandbox = IsWithinSandbox {};

    checkWithin(sandbox.dir(), sandbox.dir());
    checkWithin(sandbox.root.path() / "Missing", sandbox.root.path() / "Missing");
};

auto tAbove = test("Files/isWithin not a path above or beside the directory") = []
{
    auto sandbox = IsWithinSandbox {};

    checkNotWithin(sandbox.root.path(), sandbox.dir());
    checkNotWithin(sandbox.dir(), sandbox.dir() / "Sub");
    checkNotWithin(sandbox.root.path() / "Elsewhere" / "file.txt", sandbox.dir());
};

auto tSiblingPrefix =
    test("Files/isWithin not a sibling whose name extends the directory's") = []
{
    auto sandbox = IsWithinSandbox {};

    checkNotWithin(sandbox.sibling() / "other.txt", sandbox.dir());
    checkNotWithin(sandbox.sibling(), sandbox.dir());
    checkNotWithin(sandbox.root.path() / "Dirx" / "missing.txt", sandbox.dir());
};

auto tTrailingSeparators =
    test("Files/isWithin ignores trailing separators on either side") = []
{
    auto sandbox = IsWithinSandbox {};
    auto dirWithSlash = FilePath {sandbox.dir().str() + "/"};

    checkWithin(sandbox.dir() / "Sub" / "file.txt", dirWithSlash);
    checkWithin(FilePath {(sandbox.dir() / "Sub").str() + "/"}, sandbox.dir());
    checkWithin(dirWithSlash, sandbox.dir());
    checkWithin(sandbox.dir(), dirWithSlash);
    checkNotWithin(FilePath {sandbox.sibling().str() + "/"}, dirWithSlash);
};

auto tDotDot = test("Files/isWithin resolves .. segments before comparing") = []
{
    auto sandbox = IsWithinSandbox {};
    const auto dir = sandbox.dir();

    checkWithin(dir / "Sub" / ".." / "file.txt", dir);
    checkWithin(sandbox.root.path() / "Dirs" / ".." / "Dir" / "Sub", dir);
    checkWithin(dir / "Sub" / "..", dir);
    checkNotWithin(dir / "..", dir);
    checkNotWithin(dir / "Sub" / ".." / ".." / "Dirs" / "other.txt", dir);
    checkNotWithin(dir / "Missing" / ".." / ".." / "Dirs", dir);
    checkWithin(dir / "Sub" / "file.txt", dir / "Sub" / ".." / "Sub" / ".." / "");
    checkNotWithin(dir / "Sub" / "file.txt", sandbox.sibling() / ".." / "Dirs");
};

auto tRelative =
    test("Files/isWithin takes a relative path from the working directory") = []
{
    auto sandbox = IsWithinSandbox {};
    auto working = ScopedCurrentPath {sandbox.rootPath};

    checkWithin(FilePath {"Dir/Sub/file.txt"}, sandbox.dir());
    checkWithin(sandbox.dir() / "Sub", FilePath {"Dir"});
    checkWithin(FilePath {"Dir/Sub"}, FilePath {"./Dir"});
    checkWithin(FilePath {"Missing/deeper"}, sandbox.root.path() / "Missing");
    checkWithin(sandbox.root.path() / "Missing" / "deeper", FilePath {"Missing"});
    checkNotWithin(FilePath {"Dirs/other.txt"}, sandbox.dir());
    checkNotWithin(FilePath {"Dirs/other.txt"}, FilePath {"Dir"});
};

auto tEmpty = test("Files/isWithin nothing for an empty path") = []
{
    auto sandbox = IsWithinSandbox {};

    checkNotWithin(FilePath {}, sandbox.dir());
    checkNotWithin(sandbox.dir(), FilePath {});
};

auto tSymlinkOut =
    test("Files/isWithin follows a symlink that leads out of the directory") = []
{
    auto sandbox = IsWithinSandbox {};
    auto link = sandbox.rootPath / "Dir" / "Escape";
    auto ec = std::error_code {};
    std::filesystem::create_directory_symlink(sandbox.rootPath / "Dirs", link, ec);

    if (ec)
        return;

    checkNotWithin(sandbox.dir() / "Escape" / "other.txt", sandbox.dir());
    checkWithin(sandbox.dir() / "Escape" / "other.txt", sandbox.sibling());
};
} // namespace FilesIsWithinTests
