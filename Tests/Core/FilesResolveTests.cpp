#include "Common.h"

#include <eacp/Core/Utils/TemporaryFile.h>

using namespace nano;

namespace FilesResolveTests
{
using eacp::FilePath;

// root/dir/sub/file.txt, in a temporary folder removed afterwards.
struct Tree
{
    Tree() { writeTestFile(rootPath / "dir" / "sub" / "file.txt", "x"); }

    FilePath dir() const { return root.path() / "dir"; }
    FilePath file() const { return dir() / "sub" / "file.txt"; }

    FilePath stdCanonical(const FilePath& path) const
    {
        return FilePath {std::filesystem::canonical(eacp::toStdPath(path))};
    }

    bool linkDirectory(const FilePath& target, const FilePath& link) const
    {
        auto ec = std::error_code {};
        std::filesystem::create_directory_symlink(
            eacp::toStdPath(target), eacp::toStdPath(link), ec);
        return !ec;
    }

    eacp::TemporaryFile root;
    std::filesystem::path rootPath = eacp::toStdPath(root.path());
};

auto tAbsoluteOfRelative =
    test("Files/absolute joins a relative path to the working directory") = []
{
    auto result = eacp::Files::absolute(FilePath {"a/b.txt"});

    check(result.isAbsolute());
    check(result == FilePath::currentDirectory() / "a/b.txt");
    check(eacp::Files::absolute(FilePath {"a/../b"}).lexicallyNormal()
          == FilePath::currentDirectory() / "b");
};

auto tAbsoluteOfAbsolute = test("Files/absolute keeps an absolute path") = []
{
    auto path = FilePath::tempDirectory() / "eacp-missing" / "file.txt";

    check(eacp::Files::absolute(path) == path);
};

auto tAbsoluteOfEmpty = test("Files/absolute of nothing is empty") = []
{ check(eacp::Files::absolute(FilePath {}).empty()); };

auto tCanonicalResolvesDots = test("Files/canonical resolves . and .. segments") = []
{
    auto tree = Tree {};
    auto result =
        eacp::Files::canonical(tree.dir() / "." / "sub" / ".." / "sub" / "file.txt");

    check(result.isAbsolute());
    check(result == tree.stdCanonical(tree.file()));
    check(result.str().find("..") == std::string::npos);
    check(eacp::Files::canonical(tree.dir() / "sub" / "..")
          == tree.stdCanonical(tree.dir()));
};

auto tCanonicalOfRelative =
    test("Files/canonical makes a relative path absolute") = []
{
    auto result = eacp::Files::canonical(FilePath {"."});

    check(result.isAbsolute());
    check(result == FilePath {std::filesystem::canonical(".")});
};

auto tCanonicalFollowsSymlinks =
    test("Files/canonical names an entry once whatever symlinks reach it") = []
{
    auto tree = Tree {};
    auto link = tree.root.path() / "link";

    if (!tree.linkDirectory(tree.dir(), link))
        return;

    check(eacp::Files::canonical(link / "sub" / "file.txt")
          == eacp::Files::canonical(tree.file()));
    check(eacp::Files::canonical(link) == eacp::Files::canonical(tree.dir()));

    // A link back up the tree: every lap of the loop names the same directory.
    auto up = tree.dir() / "sub" / "up";

    if (!tree.linkDirectory(tree.dir(), up))
        return;

    check(eacp::Files::canonical(up / "sub" / "up")
          == eacp::Files::canonical(tree.dir()));
};

auto tCanonicalOfMissing =
    test("Files/canonical is empty when nothing is there") = []
{
    auto tree = Tree {};

    check(eacp::Files::canonical(tree.dir() / "missing").empty());
    check(eacp::Files::canonical(tree.dir() / "missing" / "file.txt").empty());
    check(eacp::Files::canonical(FilePath {}).empty());
};

auto tWeaklyCanonicalAppendsTheMissingRest =
    test("Files/weaklyCanonical resolves what exists and keeps the rest") = []
{
    auto tree = Tree {};

    check(
        eacp::Files::weaklyCanonical(tree.dir() / "sub" / ".." / "missing" / "x.txt")
        == eacp::Files::canonical(tree.dir()) / "missing/x.txt");
    check(eacp::Files::weaklyCanonical(tree.file())
          == eacp::Files::canonical(tree.file()));
    check(
        eacp::Files::weaklyCanonical(FilePath {"eacp-missing/x.txt"}).isAbsolute());
    check(eacp::Files::weaklyCanonical(FilePath {}).empty());
};
} // namespace FilesResolveTests
