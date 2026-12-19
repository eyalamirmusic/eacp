#pragma once

#include <eacp/Core/Utils/Common.h>

namespace eacp::Graphics
{
// Numbered " 2", " 3"... until it is none of `taken`, compared without case.
// `extension` has no dot; empty adds none.
std::string fileDropFileName(std::string_view suggestedName,
                             std::string_view extension,
                             const Vector<std::string>& taken);
} // namespace eacp::Graphics
