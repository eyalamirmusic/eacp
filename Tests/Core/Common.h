#pragma once

#include <eacp/Core/Core.h>
#include <eacp/Core/Maths/Maths.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/StdPath.h>
#include <eacp/Core/Utils/Time.h>
#include <NanoTest/NanoTest.h>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// U+00DC n U+00EF c U+00F8 d U+00E9 - U+65E5 U+672C as UTF-8: Latin-1 letters
// every Western code page has, and two CJK ones a Western code page lacks.
inline std::string nonAsciiName()
{
    const auto text = std::u8string {u8"\u00dcn\u00efc\u00f8d\u00e9-\u65e5\u672c"};
    return {text.begin(), text.end()};
}

// A fresh, empty directory under the temp directory, unique to this run and
// removed with everything in it when it goes out of scope, so a check that
// fails part-way still cleans up. It is the directory's path, so `dir / name`
// and `FilePath {dir}` work on it directly.
class ScratchDirectory : public std::filesystem::path
{
public:
    explicit ScratchDirectory(std::string_view name)
        : ScratchDirectory(eacp::TemporaryFile {"-" + std::string {name}})
    {
    }

private:
    explicit ScratchDirectory(eacp::TemporaryFile directory)
        : path(eacp::toStdPath(directory.path()))
        , owner(std::move(directory))
    {
        eacp::Files::createDirectories(owner.path());
    }

    eacp::TemporaryFile owner;
};

inline ScratchDirectory scratchDirectory(std::string_view name)
{
    return ScratchDirectory {name};
}

inline void writeTestFile(const std::filesystem::path& path,
                          std::string_view contents)
{
    eacp::Files::writeFile(eacp::FilePath {path}, contents);
}

inline eacp::Processes::ProcessOptions shellCommand(const std::string& script)
{
    auto options = eacp::Processes::ProcessOptions {};
    options.executable = "/bin/sh";
    options.arguments = {"-c", script};
    return options;
}

inline std::string readTestFile(const std::filesystem::path& path)
{
    return eacp::Files::readFile(eacp::FilePath {path});
}

inline void writeAtomically(const std::filesystem::path& path,
                            std::string_view contents)
{
    eacp::Files::writeFileAtomically(eacp::FilePath {path}, contents);
}

inline std::vector<std::string>
    relativeNames(const std::filesystem::path& root,
                  const eacp::Vector<eacp::Files::DirectoryEntry>& entries)
{
    auto names = std::vector<std::string> {};

    for (const auto& entry: entries)
        names.push_back(
            eacp::toStdPath(entry.path).lexically_relative(root).generic_string());

    return names;
}
