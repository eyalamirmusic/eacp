#pragma once

#include <string_view>

namespace eacp::Console
{
// Writes line and a newline to stdout, flushed.
void print(std::string_view line);

// The same to stderr.
void printError(std::string_view line);
} // namespace eacp::Console
