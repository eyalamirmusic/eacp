#pragma once

#include "Common.h"
#include "FilePath.h"

namespace eacp::Zip
{
// An archive or an entry can outgrow an int, so count one with getSize().
using Bytes = Vector<std::uint8_t>;

enum class Level
{
    none,
    fastest,
    normal,
    best
};

struct Entry
{
    // As stored, '/' separated, with a trailing '/' on a directory.
    std::string name;
    std::uint64_t size = 0;
    std::uint64_t compressedSize = 0;

    // Seconds since the Unix epoch, 0 when the archive stores none.
    std::int64_t modificationTime = 0;
    bool isDirectory = false;
};

// Every entry counts, directories and skipped ones included; bytes are the
// uncompressed sizes the archive declares.
struct ExtractProgress
{
    int entriesDone = 0;
    int entriesTotal = 0;
    std::uint64_t bytesDone = 0;
    std::uint64_t bytesTotal = 0;
};

// Called as an extraction moves; return false to cancel it.
using ExtractProgressFunc = std::function<bool(const ExtractProgress&)>;

// The bytes inflated per write while extracting, and the most between two
// progress calls.
inline constexpr std::size_t extractChunkSize = std::size_t {1} << 20;

// Never throws: ask isValid(). A file is memory-mapped, so read one something
// else may truncate through the Bytes constructor. Move-only.
class Reader
{
public:
    explicit Reader(const FilePath& path);
    explicit Reader(Bytes bytes);

    bool isValid() const;

    // Why the last operation failed, empty when it did not.
    std::string errorMessage() const;

    int numEntries() const;
    Vector<Entry> entries() const;

    // Names match exactly, case included.
    bool contains(std::string_view name) const;
    std::optional<Entry> find(std::string_view name) const;

    // The whole entry, inflated. Nullopt when there is no such entry, it is a
    // directory, or its data is corrupt.
    std::optional<Bytes> read(std::string_view name) const;
    std::optional<std::string> readText(std::string_view name) const;

    // Replaces target and creates its parents; on failure or a cancel the
    // incomplete file is removed.
    bool extract(std::string_view name,
                 const FilePath& target,
                 const ExtractProgressFunc& onProgress = {}) const;

    // Skips, and returns false for, entries that would land outside directory;
    // a cancel keeps finished entries and removes the one being written.
    bool extractAll(const FilePath& directory,
                    const ExtractProgressFunc& onProgress) const;

    bool extractAll(const FilePath& directory) const;

private:
    struct Impl;
    Pimpl<Impl> impl;
};

// Builds in memory; finish() or writeTo() ends the writer. Move-only.
class Writer
{
public:
    Writer();

    // Why the last operation failed, empty when it did not.
    std::string errorMessage() const;

    bool add(std::string_view name,
             Span<const std::uint8_t> bytes,
             Level level = Level::normal);

    bool add(std::string_view name,
             std::string_view text,
             Level level = Level::normal);

    // The file at `path` under `name`, read in full at the call.
    bool addFile(std::string_view name,
                 const FilePath& path,
                 Level level = Level::normal);

    // Every regular file under `directory`, recursively, named by its path
    // relative to `directory` under `prefix` ("" puts them at the root).
    bool addDirectory(const FilePath& directory,
                      std::string_view prefix = {},
                      Level level = Level::normal);

    // Empty when nothing was added or writing failed: see errorMessage().
    Bytes finish();

    bool writeTo(const FilePath& path);

private:
    struct Impl;
    Pimpl<Impl> impl;
};

// A zlib stream (RFC 1950).
Bytes compress(Span<const std::uint8_t> bytes, Level level = Level::normal);
Bytes compress(std::string_view text, Level level = Level::normal);

// A gzip member (RFC 1952).
Bytes gzip(Span<const std::uint8_t> bytes, Level level = Level::normal);
Bytes gzip(std::string_view text, Level level = Level::normal);

// The reverse. Nullopt when the stream is not a valid zlib stream.
std::optional<Bytes> decompress(Span<const std::uint8_t> stream);
std::optional<std::string> decompressText(Span<const std::uint8_t> stream);
} // namespace eacp::Zip
