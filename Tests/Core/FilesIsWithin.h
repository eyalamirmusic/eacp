#pragma once

#include "Common.h"

#include <eacp/Core/Utils/TemporaryFile.h>

// Files::isWithin and File::isUnder are one check behind two doors, so every
// case asks both.
inline void checkWithin(const eacp::FilePath& path, const eacp::FilePath& directory)
{
    nano::check(eacp::Files::isWithin(path, directory),
                path.str() + " should be within " + directory.str());
    nano::check(eacp::File {path}.isUnder(directory),
                path.str() + " should be under " + directory.str());
}

inline void checkNotWithin(const eacp::FilePath& path,
                           const eacp::FilePath& directory)
{
    nano::check(!eacp::Files::isWithin(path, directory),
                path.str() + " should not be within " + directory.str());
    nano::check(!eacp::File {path}.isUnder(directory),
                path.str() + " should not be under " + directory.str());
}

// root/Dir holds a file and a folder, root/Dirs is the sibling whose name
// starts with Dir's.
struct IsWithinSandbox
{
    IsWithinSandbox()
    {
        writeTestFile(rootPath / "Dir" / "Sub" / "file.txt", "x");
        writeTestFile(rootPath / "Dirs" / "other.txt", "x");
    }

    eacp::FilePath dir() const { return eacp::FilePath {rootPath / "Dir"}; }
    eacp::FilePath sibling() const { return eacp::FilePath {rootPath / "Dirs"}; }

    eacp::TemporaryFile root;
    std::filesystem::path rootPath = eacp::toStdPath(root.path());
};
