#pragma once

#include "FilePath.h"

#include <cstddef>
#include <cstdint>

namespace eacp::Detail
{

struct MappingFile
{
    // A file descriptor on POSIX, a HANDLE on Windows.
    std::intptr_t handle = -1;
    std::uint64_t size = 0;

    constexpr bool isOpen() const { return handle != -1; }
};

// Fails for anything but a regular file.
MappingFile openForMapping(const FilePath& path);
void closeMappingFile(MappingFile& file);

// What a mapping offset must be a multiple of.
int mappingGranularity();

struct MappedRegion
{
    void* address = nullptr;
    std::size_t length = 0;
};

// alignedOffset is a multiple of mappingGranularity() with length bytes inside
// the file. Empty on failure. The file may be closed as soon as this returns.
MappedRegion mapRegion(const MappingFile& file,
                       std::uint64_t alignedOffset,
                       std::size_t length);

void unmapRegion(const MappedRegion& region);

} // namespace eacp::Detail
