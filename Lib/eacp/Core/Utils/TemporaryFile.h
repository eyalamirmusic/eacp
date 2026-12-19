#pragma once

#include "FilePath.h"

#include <string_view>

namespace eacp
{
// A unique path, file or directory, removed on destruction. Nothing is created
// on disk. Move-only.
class TemporaryFile
{
public:
    // In FilePath::tempDirectory(). The suffix is used as written: ".zip", not
    // "zip".
    explicit TemporaryFile(std::string_view suffix = {});

    TemporaryFile(const FilePath& directory, std::string_view suffix);

    ~TemporaryFile();

    TemporaryFile(TemporaryFile&& other) noexcept;
    TemporaryFile& operator=(TemporaryFile&& other) noexcept;

    TemporaryFile(const TemporaryFile&) = delete;
    TemporaryFile& operator=(const TemporaryFile&) = delete;

    const FilePath& path() const;

    // Not removed with this object.
    FilePath sibling(std::string_view name) const;

private:
    void remove();

    FilePath filePath;
};
} // namespace eacp
