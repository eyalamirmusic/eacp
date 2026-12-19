#pragma once

#include "Common.h"
#include "FilePath.h"

namespace eacp
{
// Reads a file in bounded chunks. Move-only.
class File
{
public:
    explicit File(FilePath path);

    const FilePath& path() const;

    bool exists() const;
    bool isRegularFile() const;

    // Files::isWithin: true for root itself too.
    bool isUnder(const FilePath& root) const;

    // 0 if the file is missing or not a regular file.
    std::uint64_t size() const;

    // Comparable only with another stamp from this run, not a wall-clock time;
    // pair it with size(). 0 when the file is missing.
    std::int64_t modificationTime() const;

    // A no-op once already open.
    bool openForRead();

    bool isOpen() const;

    // The number of bytes read, 0 at end of file. Opens the file on first use.
    int read(std::uint64_t offset, Span<std::uint8_t> out);

private:
    struct Impl;

    FilePath filePath;
    Pimpl<Impl> impl;
};
} // namespace eacp
