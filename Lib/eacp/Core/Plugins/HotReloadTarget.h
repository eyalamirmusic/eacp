#pragma once

#include "../Process/Process.h"

#include <string>
#include <string_view>

namespace eacp::Plugins
{
struct HotReloadTarget
{
    std::string_view library;
    std::string_view cmake;
    std::string_view buildDirectory;
    std::string_view config;
    std::string_view target;
    std::string_view sourceDirectory;

    // Absolute, separated by '|'; empty watches the whole source directory.
    std::string_view sources;

    // A file of NAME=value lines added to the build's environment; optional.
    std::string_view buildEnvironment;

    // Empty means the module's path with .pdb.
    std::string_view symbols;
};

// cmake --build for the target's library alone.
Processes::ProcessOptions hotReloadBuildCommand(const HotReloadTarget& target);
} // namespace eacp::Plugins
