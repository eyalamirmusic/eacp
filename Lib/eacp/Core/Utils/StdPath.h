#pragma once

#include "FilePath.h"

#include <filesystem>

// For implementation files: public headers take FilePath.
namespace eacp
{
std::filesystem::path toStdPath(const FilePath& path);
} // namespace eacp
