#include "FilesIsWithin.h"

#include <eacp/Core/Utils/FilesPlatform.h>
#include <eacp/Core/Utils/Strings.h>

using namespace nano;

namespace FilesIsWithinWindowsTests
{
using eacp::FilePath;

FilePath forwardSlashed(const FilePath& path)
{
    return FilePath {eacp::Detail::replaceSeparators(path.str(), '\\', '/')};
}

FilePath backslashed(const FilePath& path)
{
    return FilePath {eacp::Detail::replaceSeparators(path.str(), '/', '\\')};
}

FilePath upperCased(const FilePath& path)
{
    return FilePath {eacp::Strings::toUpper(path.str())};
}

FilePath lowerCased(const FilePath& path)
{
    return FilePath {eacp::Strings::toLower(path.str())};
}

FilePath withDriveLetterFlipped(const FilePath& path)
{
    auto text = path.str();
    auto& letter = text.front();
    letter = letter >= 'a' ? eacp::Strings::toUpperAscii(letter)
                           : eacp::Strings::toLowerAscii(letter);
    return FilePath {text};
}

auto tSeparators =
    test("Files/isWithin treats forward slashes and backslashes alike") = []
{
    auto sandbox = IsWithinSandbox {};
    const auto file = FilePath {sandbox.rootPath / "Dir" / "Sub" / "file.txt"};
    const auto missing = FilePath {sandbox.rootPath / "Dir" / "New" / "x.txt"};

    checkWithin(forwardSlashed(file), backslashed(sandbox.dir()));
    checkWithin(backslashed(file), forwardSlashed(sandbox.dir()));
    checkWithin(forwardSlashed(missing), backslashed(sandbox.dir()));
    checkWithin(backslashed(missing), forwardSlashed(sandbox.dir()));
    checkWithin(forwardSlashed(sandbox.dir()), backslashed(sandbox.dir()));
    checkNotWithin(forwardSlashed(sandbox.sibling()), backslashed(sandbox.dir()));
};

auto tCase = test("Files/isWithin ignores the case of names on Windows") = []
{
    auto sandbox = IsWithinSandbox {};
    const auto file = FilePath {sandbox.rootPath / "Dir" / "Sub" / "file.txt"};

    checkWithin(upperCased(file), sandbox.dir());
    checkWithin(file, upperCased(sandbox.dir()));
    checkWithin(lowerCased(file), upperCased(sandbox.dir()));
    checkWithin(upperCased(sandbox.dir()), lowerCased(sandbox.dir()));
    checkWithin(FilePath {sandbox.rootPath / "Dir" / "New" / "deeper.txt"},
                FilePath {sandbox.rootPath / "Dir" / "NEW"});
    checkWithin(lowerCased(FilePath {sandbox.rootPath / "Missing" / "x"}),
                upperCased(FilePath {sandbox.rootPath / "Missing"}));
    checkNotWithin(upperCased(sandbox.sibling()), lowerCased(sandbox.dir()));
};

auto tDriveLetter = test("Files/isWithin ignores the case of the drive letter") = []
{
    auto sandbox = IsWithinSandbox {};
    const auto file = FilePath {sandbox.rootPath / "Dir" / "Sub" / "file.txt"};

    checkWithin(withDriveLetterFlipped(file), sandbox.dir());
    checkWithin(file, withDriveLetterFlipped(sandbox.dir()));
    checkWithin(withDriveLetterFlipped(sandbox.dir()), sandbox.dir());
    checkNotWithin(withDriveLetterFlipped(sandbox.sibling()), sandbox.dir());
};

// The administrative share of the temporary directory's drive, when this
// account may open it.
FilePath adminShareOf(const std::filesystem::path& path)
{
    auto text = path.wstring();

    if (text.size() < 3 || text[1] != L':')
        return {};

    auto share = std::filesystem::path {L"\\\\localhost\\" + text.substr(0, 1) + L"$"
                                        + text.substr(2)};
    auto ec = std::error_code {};
    return std::filesystem::exists(share, ec) ? FilePath {share} : FilePath {};
}

auto tUnc = test("Files/isWithin compares UNC paths by server, share and names") = []
{
    auto sandbox = IsWithinSandbox {};
    auto share = adminShareOf(sandbox.rootPath);

    if (share.empty())
        return;

    checkWithin(share / "Dir" / "Sub" / "file.txt", share / "Dir");
    checkWithin(lowerCased(share / "Dir" / "Sub"), upperCased(share / "Dir"));
    checkWithin(forwardSlashed(share / "Dir" / "Sub"), share / "Dir");
    checkNotWithin(share / "Dirs" / "other.txt", share / "Dir");
    checkNotWithin(share / "Dir", share / "Dir" / "Sub");
};
} // namespace FilesIsWithinWindowsTests
