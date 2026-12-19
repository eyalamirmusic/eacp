#pragma once

#include "Common.h"

namespace eacp
{

// Names and values are UTF-8 on every platform.
std::optional<std::string> getEnv(std::string_view name);

// Empty when unset.
std::string getEnvValue(std::string_view name);

// Strings::tryParseBool of the trimmed value; nullopt when unset or unparseable.
std::optional<bool> getEnvBool(std::string_view name);

// Whether a switch is on: getEnvBool, with unset and unparseable as off.
bool getEnvFlag(std::string_view name);

void setEnv(std::string_view name, std::string_view value);

// getEnv answers nullopt after this.
void unsetEnv(std::string_view name);

// Sets a variable, or with nullopt removes it, for the life of the object, then
// puts back what it found: the old value, or unset if it was unset.
class ScopedEnv
{
public:
    ScopedEnv(std::string_view nameToUse, std::optional<std::string_view> value);
    ~ScopedEnv();

    ScopedEnv(const ScopedEnv&) = delete;
    ScopedEnv& operator=(const ScopedEnv&) = delete;

private:
    std::string name;
    std::optional<std::string> previous;
};

} // namespace eacp
