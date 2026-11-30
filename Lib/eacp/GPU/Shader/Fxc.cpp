#include "Fxc.h"

#include <eacp/Core/Utils/Environment.h>

#include <array>
#include <atomic>
#include <utility>

namespace eacp::GPU::Fxc
{
namespace
{
constexpr auto names = std::array {
    std::pair {Optimization::standard, std::string_view {"default"}},
    std::pair {Optimization::skip, std::string_view {"skip"}},
    std::pair {Optimization::level0, std::string_view {"0"}},
    std::pair {Optimization::level1, std::string_view {"1"}},
    std::pair {Optimization::level2, std::string_view {"2"}},
    std::pair {Optimization::level3, std::string_view {"3"}},
};

std::atomic<Optimization>& chosenOptimization()
{
    static auto chosen = std::atomic {Optimization::standard};
    return chosen;
}

std::optional<Optimization> environmentOverride()
{
    if (auto value = getEnv("EACP_FXC_OPTIMIZATION"))
        return parseOptimization(*value);

    return std::nullopt;
}
} // namespace

void setOptimization(Optimization optimization)
{
    chosenOptimization() = optimization;
}

Optimization getOptimization()
{
    return environmentOverride().value_or(chosenOptimization().load());
}

std::string_view optimizationName(Optimization optimization)
{
    for (auto [value, name]: names)
        if (value == optimization)
            return name;

    return "unknown";
}

std::optional<Optimization> parseOptimization(std::string_view name)
{
    for (auto [value, spelled]: names)
        if (spelled == name)
            return value;

    return std::nullopt;
}
} // namespace eacp::GPU::Fxc
