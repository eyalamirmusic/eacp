#pragma once

#include <string>
#include <typeinfo>

namespace eacp::GPU
{
// The shader class's name as written in C++, namespaces included.
std::string getShaderTypeName(const std::type_info& type);
} // namespace eacp::GPU
