#pragma once

#include "../Utils/Common.h"

namespace eacp::Apps::Detail
{
// On Windows, replaces each entry that is the ANSI form of the matching process
// argument with its UTF-8; elsewhere does nothing.
void recoverUtf8Arguments(Vector<std::string>& arguments);
} // namespace eacp::Apps::Detail
