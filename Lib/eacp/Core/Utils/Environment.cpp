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

static void setOrUnsetEnv(std::string_view name,
                          std::optional<std::string_view> value)
{
    if (value)
        setEnv(name, *value);
    else
        unsetEnv(name);
}

ScopedEnv::ScopedEnv(std::string_view nameToUse,
                     std::optional<std::string_view> value)
    : name(nameToUse)
    , previous(getEnv(nameToUse))
{
    setOrUnsetEnv(name, value);
}

ScopedEnv::~ScopedEnv()
{
    setOrUnsetEnv(name, previous);
}

} // namespace eacp
