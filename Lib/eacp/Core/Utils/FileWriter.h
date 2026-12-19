#pragma once

#include "Common.h"
#include "FilePath.h"

namespace eacp
{
// Closes the file on destruction. Neither copyable nor movable.
class FileWriter
{
public:
    enum class Mode
    {
        truncate,

        // seek() can still move back before the old end.
        append
    };

    // Creates the file and its parent directories. Check isOpen() before
    // writing.
    explicit FileWriter(const FilePath& path, Mode mode = Mode::truncate);

    FileWriter(const FileWriter&) = delete;
    FileWriter& operator=(const FileWriter&) = delete;
    FileWriter(FileWriter&&) = delete;
    FileWriter& operator=(FileWriter&&) = delete;

    const FilePath& path() const;
    bool isOpen() const;

    bool write(Span<const std::uint8_t> bytes);
    bool write(std::string_view text);

    // Past the end is allowed: the next write leaves a gap that reads as zeros.
    bool seek(std::uint64_t offset);
    std::uint64_t position() const;

    bool flush();

    // Cuts the file off at the current position.
    bool truncate();

private:
    struct Impl;

    FilePath filePath;
    Pimpl<Impl> impl;
};
} // namespace eacp
