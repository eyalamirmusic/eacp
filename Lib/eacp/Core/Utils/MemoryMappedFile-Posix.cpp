#include "MemoryMappedFilePlatform.h"
#include "UniqueFd.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace eacp::Detail
{
MappingFile openForMapping(const FilePath& path)
{
    auto descriptor =
        Posix::UniqueFd {::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK)};

    if (!descriptor)
        return {};

    struct stat info = {};

    if (::fstat(descriptor.get(), &info) != 0 || !S_ISREG(info.st_mode))
        return {};

    auto file = MappingFile {};
    file.handle = descriptor.release();
    file.size = static_cast<std::uint64_t>(info.st_size);

    return file;
}

void closeMappingFile(MappingFile& file)
{
    if (file.isOpen())
        ::close(static_cast<int>(file.handle));

    file = {};
}

int mappingGranularity()
{
    static const auto pageSize = []
    {
        constexpr auto fallbackPageSize = 4096;
        auto reported = ::sysconf(_SC_PAGESIZE);

        return reported > 0 ? static_cast<int>(reported) : fallbackPageSize;
    }();

    return pageSize;
}

MappedRegion mapRegion(const MappingFile& file,
                       std::uint64_t alignedOffset,
                       std::size_t length)
{
    auto* address = ::mmap(nullptr,
                           length,
                           PROT_READ,
                           MAP_PRIVATE,
                           static_cast<int>(file.handle),
                           static_cast<off_t>(alignedOffset));

    if (address == MAP_FAILED)
        return {};

    return {address, length};
}

void unmapRegion(const MappedRegion& region)
{
    if (region.address != nullptr)
        ::munmap(region.address, region.length);
}
} // namespace eacp::Detail
