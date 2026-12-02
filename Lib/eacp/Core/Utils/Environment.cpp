#include "Environment.h"

namespace eacp
{

std::string getEnvValue(std::string_view name)
{
    return getEnv(name).value_or(std::string {});
}

std::optional<bool> getEnvBool(std::string_view name)
{
    const auto value = getEnv(name);

    if (!value)
        return std::nullopt;

    return Strings::tryParseBool(Strings::trimmedView(*value));
}

bool getEnvFlag(std::string_view name)
{
    return getEnvBool(name).value_or(false);
}

} // namespace eacp
