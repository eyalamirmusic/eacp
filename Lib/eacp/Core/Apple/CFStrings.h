#pragma once

#include "CFRef.h"

#include <string>
#include <string_view>

namespace eacp::Strings
{
// Never null: embedded NULs are kept, and invalid UTF-8 becomes U+FFFD.
CFRef<CFStringRef> toCFString(std::string_view input);

// Empty for null. Embedded NULs are kept; an unpaired surrogate becomes U+FFFD.
std::string toStdString(CFStringRef string);
} // namespace eacp::Strings
