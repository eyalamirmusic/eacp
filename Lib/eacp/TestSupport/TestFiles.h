#pragma once

#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/StdPath.h>
#include <eacp/Core/Utils/TemporaryFile.h>

#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace eacp::Testing
{
// The path of a new, empty directory that no other thread or process is given,
// even for the same name. The destructor removes it with everything in it; a
// killed process leaves it in the temp directory. Throws std::runtime_error when
// it can't be created.
class ScratchDirectory : public std::filesystem::path
{
public:
    explicit ScratchDirectory(std::string_view name)
        : ScratchDirectory(eacp::TemporaryFile {"-" + Files::legalFileName(name)})
    {
    }

private:
    explicit ScratchDirectory(eacp::TemporaryFile directory)
        : path(eacp::toStdPath(directory.path()))
        , owner(std::move(directory))
    {
        if (!Files::createDirectories(owner.path()))
            throw std::runtime_error {"Can't create the scratch directory "
                                      + owner.path().str()};
    }

    eacp::TemporaryFile owner;
};

inline ScratchDirectory scratchDirectory(std::string_view name)
{
    return ScratchDirectory {name};
}

// Creates parent directories first. Throws std::runtime_error on failure.
inline void writeTestFile(const std::filesystem::path& path,
                          std::string_view contents)
{
    Files::writeFile(FilePath {path}, contents);
}

// Empty when the file can't be read.
inline std::string readTestFile(const std::filesystem::path& path)
{
    return Files::readFile(FilePath {path});
}
} // namespace eacp::Testing
