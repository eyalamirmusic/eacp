#pragma once

#include <eacp/Core/Utils/FilePath.h>

namespace eacp::Gallery
{
// Where the recording demos write their clips, created if missing: Downloads,
// the app's Documents on iOS, or the temp folder when that cannot be made.
FilePath recordingsDirectory();
} // namespace eacp::Gallery
