#include "MemoryMappedFilePlatform.h"
#include "UniqueHandle-Windows.h"

namespace eacp::Detail
{
MappingFile openForMapping(const FilePath& path)
{
    // Shared every way a POSIX open is, so mapping a file is no more
    // restrictive here than there. Truncation stays impossible regardless:
    // that is refused for as long as a section is open on the file, not
    // arranged by the share mode.
    auto handle = Windows::UniqueHandle {
        ::CreateFileW(path.wide().c_str(),
                      GENERIC_READ,
                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                      nullptr,
                      OPEN_EXISTING,
                      FILE_ATTRIBUTE_NORMAL,
                      nullptr)};

    if (!handle)
        return {};

    // The FILE_TYPE_DISK test is what S_ISREG does on the other side: a pipe
    // or a console opens perfectly well and has no size to map.
    auto size = LARGE_INTEGER {};

    if (::GetFileType(handle.get()) != FILE_TYPE_DISK
        || !::GetFileSizeEx(handle.get(), &size))
        return {};

    auto file = MappingFile {};
    file.handle = reinterpret_cast<std::intptr_t>(handle.release());
    file.size = static_cast<std::uint64_t>(size.QuadPart);

    return file;
}

void closeMappingFile(MappingFile& file)
{
    if (file.isOpen())
        ::CloseHandle(reinterpret_cast<HANDLE>(file.handle));

    file = {};
}

int mappingGranularity()
{
    static const auto granularity = []
    {
        auto info = SYSTEM_INFO {};
        ::GetSystemInfo(&info);

        return static_cast<int>(info.dwAllocationGranularity);
    }();

    return granularity;
}

MappedRegion mapRegion(const MappingFile& file,
                       std::uint64_t alignedOffset,
                       std::size_t length)
{
    // A zero maximum size means the size of the file, which is what every
    // window here fits inside.
    auto section = Windows::UniqueHandle {
        ::CreateFileMappingW(reinterpret_cast<HANDLE>(file.handle),
                             nullptr,
                             PAGE_READONLY,
                             0,
                             0,
                             nullptr)};

    if (!section)
        return {};

    auto offset = ULARGE_INTEGER {};
    offset.QuadPart = alignedOffset;

    auto* address = ::MapViewOfFile(
        section.get(), FILE_MAP_READ, offset.HighPart, offset.LowPart, length);

    // The view holds its own reference to the section, so the handle has done
    // its job the moment the mapping exists.
    section.reset();

    if (address == nullptr)
        return {};

    return {address, length};
}

void unmapRegion(const MappedRegion& region)
{
    if (region.address != nullptr)
        ::UnmapViewOfFile(region.address);
}
} // namespace eacp::Detail
