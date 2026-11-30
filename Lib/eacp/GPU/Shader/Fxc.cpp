#include "Fxc.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Logging.h>

#include <array>
#include <atomic>
#include <set>
#include <string>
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

void reportUnparseable(const std::string& value, Optimization used)
{
    static auto mutex = Threads::Mutex {};
    static auto reported = std::set<std::string> {};

    {
        auto lock = Threads::ScopedLock {mutex};

        if (!reported.insert(value).second)
            return;
    }

    LOG("GPU: ",
        environmentVariable,
        "='",
        value,
        "' is not an FXC optimization level; expected ",
        acceptedNames(),
        ". Compiling at ",
        optimizationName(used),
        " instead");
}
} // namespace

void setOptimization(Optimization optimization)
{
    chosenOptimization() = optimization;
}

Optimization getOptimization()
{
    const auto chosen = chosenOptimization().load();
    const auto value = getEnv(environmentVariable);

    if (!value)
        return chosen;

    if (auto parsed = parseOptimization(*value))
        return *parsed;

    reportUnparseable(*value, chosen);
    return chosen;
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

std::string_view acceptedNames()
{
    return "default, skip, 0, 1, 2 or 3";
}
} // namespace eacp::GPU::Fxc
