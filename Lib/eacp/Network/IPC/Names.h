#pragma once

#include <string>
#include <string_view>

namespace eacp::IPC::detail
{

std::string foldToFileName(std::string_view name);

} // namespace eacp::IPC::detail
