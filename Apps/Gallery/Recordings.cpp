#include "Recordings.h"

#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Utils/Files.h>

namespace eacp::Gallery
{
namespace
{
FilePath preferredRecordingsDirectory()
{
    if constexpr (Platform::isIOS())
        return FilePath::documentsDirectory();
    else
        return FilePath::downloadsDirectory();
}
} // namespace

FilePath recordingsDirectory()
{
    auto directory = preferredRecordingsDirectory();

    if (!directory.empty() && Files::createDirectories(directory))
        return directory;

    return FilePath::tempDirectory();
}
} // namespace eacp::Gallery
