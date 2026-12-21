#include "AdapterSelection.h"

#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/Strings.h>

#include <atomic>

namespace eacp::GPU
{
namespace
{
std::atomic<PowerPreference> requestedPowerPreference {
    PowerPreference::SystemDefault};

std::atomic<bool> powerPreferenceClaimed {false};

int rankAdapter(AdapterKind kind, PowerPreference preference, bool preferSoftware)
{
    const auto high = preference == PowerPreference::HighPerformance;
    const auto low = preference == PowerPreference::LowPower;

    switch (kind)
    {
        case AdapterKind::Discrete:
            return high ? 4 : low ? 3 : 2;
        case AdapterKind::Integrated:
            return low ? 4 : high ? 3 : 2;
        case AdapterKind::Virtual:
            return 2;
        case AdapterKind::Cpu:
            return preferSoftware ? 5 : 1;
        case AdapterKind::Other:
            break;
    }

    return 0;
}

std::optional<PowerPreference> powerPreferenceFromEnvironment()
{
    const auto value = getEnv("EACP_GPU_POWER");

    if (!value)
        return std::nullopt;

    const auto parsed = parsePowerPreference(*value);

    if (!parsed)
        LOG_ONCE("GPU: EACP_GPU_POWER=",
                 *value,
                 " is not default, low or high; it is ignored");

    return parsed;
}
} // namespace

std::optional<int> chooseAdapter(std::span<const AdapterCandidate> candidates,
                                 PowerPreference preference,
                                 bool preferSoftware)
{
    auto best = std::optional<int> {};
    auto bestRank = -1;

    for (auto index = 0; index < static_cast<int>(candidates.size()); ++index)
    {
        const auto& candidate = candidates[static_cast<std::size_t>(index)];

        if (!candidate.eligible)
            continue;

        const auto rank = rankAdapter(candidate.kind, preference, preferSoftware);

        if (rank > bestRank)
        {
            bestRank = rank;
            best = index;
        }
    }

    return best;
}

std::optional<PowerPreference> parsePowerPreference(std::string_view text)
{
    const auto lowered = Strings::toLower(Strings::trimmedView(text));

    if (lowered == "default")
        return PowerPreference::SystemDefault;

    if (lowered == "low")
        return PowerPreference::LowPower;

    if (lowered == "high")
        return PowerPreference::HighPerformance;

    return std::nullopt;
}

const char* describePowerPreference(PowerPreference preference)
{
    switch (preference)
    {
        case PowerPreference::LowPower:
            return "low power";
        case PowerPreference::HighPerformance:
            return "high performance";
        case PowerPreference::SystemDefault:
            break;
    }

    return "system default";
}

void setPowerPreference(PowerPreference preference)
{
    if (powerPreferenceClaimed.load())
    {
        LOG("GPU: setPowerPreference(",
            describePowerPreference(preference),
            ") came after the GPU was chosen; it has no effect");
        return;
    }

    requestedPowerPreference.store(preference);
}

PowerPreference getPowerPreference()
{
    return powerPreferenceFromEnvironment().value_or(
        requestedPowerPreference.load());
}

PowerPreference claimPowerPreference()
{
    powerPreferenceClaimed.store(true);
    return getPowerPreference();
}
} // namespace eacp::GPU
