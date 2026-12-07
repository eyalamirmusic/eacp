#pragma once

#include "Common.h"

namespace eacp
{

// Reads an environment variable, or nullopt when it is unset. Names and values
// are UTF-8 on every platform. Implemented per platform: Environment-Windows.cpp
// reads the process's environment block with GetEnvironmentVariableW, and
// setEnv/unsetEnv write it and the C runtime's copy together;
// Environment-Posix.cpp uses std::getenv.
std::optional<std::string> getEnv(std::string_view name);

// Reads an environment variable, or an empty string when it is unset, for
// callers that treat "unset" and "empty" the same.
std::string getEnvValue(std::string_view name);

// Reads an environment variable as a boolean switch: Strings::tryParseBool of
// the trimmed value (1/0, true/false, yes/no, on/off, case ignored), or nullopt
// when it is unset, empty or none of those.
std::optional<bool> getEnvBool(std::string_view name);

// Whether a switch is on: getEnvBool, with unset and unparseable as off.
bool getEnvFlag(std::string_view name);

// Sets (or overwrites) an environment variable for this process.
void setEnv(std::string_view name, std::string_view value);

// Removes one, so that getEnv answers nullopt again. Not the same as setting it
// to the empty string: code that asks whether a variable is present at all
// tells those two apart, and anything putting back what it found needs to be
// able to put back "nothing".
void unsetEnv(std::string_view name);

} // namespace eacp
