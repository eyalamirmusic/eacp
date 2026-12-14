#pragma once

#include <eacp/Core/Utils/Common.h>

namespace eacp::Graphics
{
// The name a dropped item is saved under, on a platform whose drags carry data
// and a suggested name rather than a path (iOS): the suggestion, or "Dropped
// File" when there is none, as one path component, with the extension added
// unless it already ends in it, and " 2", " 3"... before the extension until it
// is none of `taken`, compared without case as APFS does. The extension is
// written without its dot; empty adds none.
std::string fileDropFileName(std::string_view suggestedName,
                             std::string_view extension,
                             const Vector<std::string>& taken);
} // namespace eacp::Graphics
