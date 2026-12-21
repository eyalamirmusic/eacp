#pragma once

#include "PowerPreference.h"

#include <optional>
#include <span>
#include <string_view>

namespace eacp::GPU
{
enum class AdapterKind
{
    Discrete,
    Integrated,
    Virtual,
    Cpu,
    Other
};

struct AdapterCandidate
{
    AdapterKind kind = AdapterKind::Other;
    bool eligible = false;
};

// Candidates in the system's enumeration order; the index of the one to use.
// preferSoftware puts a CPU adapter first, over any preference.
std::optional<int> chooseAdapter(std::span<const AdapterCandidate> candidates,
                                 PowerPreference preference,
                                 bool preferSoftware);

// "default", "low" or "high", in any case and surrounded by any whitespace.
std::optional<PowerPreference> parsePowerPreference(std::string_view text);

const char* describePowerPreference(PowerPreference preference);

// For a backend, at the moment it picks its adapter: later setter calls warn.
PowerPreference claimPowerPreference();
} // namespace eacp::GPU
