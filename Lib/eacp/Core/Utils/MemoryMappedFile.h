#pragma once

#include "Common.h"
#include "FilePath.h"

namespace eacp
{
// A read-only mapping of a file. Move-only. On POSIX, another process
// truncating the file makes touching its bytes raise SIGBUS.
class MemoryMappedFile
{
public:
    static constexpr std::uint64_t toEndOfFile = ~std::uint64_t {0};

    // offset needs no alignment; a length past the end is clamped. Never
    // throws: invalid when the file can't be read or offset is past its end.
    explicit MemoryMappedFile(const FilePath& path,
                              std::uint64_t offset = 0,
                              std::uint64_t length = toEndOfFile);

    const FilePath& path() const;

    bool isValid() const;

    // Empty, yet valid, for an empty file. Count the span with getSize(): its
    // size() asserts the count fits an int.
    Span<const std::uint8_t> bytes() const;
    std::string_view text() const;

    std::size_t size() const;
    bool empty() const;

private:
    struct Native;

    FilePath filePath;
    Pimpl<Native> impl;
};
} // namespace eacp
