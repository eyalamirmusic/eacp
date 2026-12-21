#include "Common.h"

#include <eacp/Core/Utils/Environment.h>
#include <eacp/GPU/Device/AdapterSelection.h>

namespace PowerPreferenceTests
{
using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

constexpr auto integrated = AdapterCandidate {AdapterKind::Integrated, true};
constexpr auto discrete = AdapterCandidate {AdapterKind::Discrete, true};
constexpr auto virtualGpu = AdapterCandidate {AdapterKind::Virtual, true};
constexpr auto cpu = AdapterCandidate {AdapterKind::Cpu, true};
constexpr auto ineligibleDiscrete = AdapterCandidate {AdapterKind::Discrete, false};

std::optional<int> choose(std::initializer_list<AdapterCandidate> candidates,
                          PowerPreference preference,
                          bool preferSoftware = false)
{
    return chooseAdapter(
        std::span<const AdapterCandidate> {candidates.begin(), candidates.size()},
        preference,
        preferSoftware);
}

auto tTheDisplayGpuListedFirstWinsByDefault =
    test("PowerPreference/theDisplayGpuListedFirstWinsByDefault") = []
{
    check(choose({integrated, discrete}, PowerPreference::SystemDefault) == 0);
    check(choose({discrete, integrated}, PowerPreference::SystemDefault) == 0);
};

auto tHighPerformanceTakesTheDiscreteGpu =
    test("PowerPreference/highPerformanceTakesTheDiscreteGpu") = []
{
    check(choose({integrated, discrete}, PowerPreference::HighPerformance) == 1);
    check(choose({discrete, integrated}, PowerPreference::HighPerformance) == 0);
};

auto tLowPowerTakesTheIntegratedGpu =
    test("PowerPreference/lowPowerTakesTheIntegratedGpu") = []
{
    check(choose({integrated, discrete}, PowerPreference::LowPower) == 0);
    check(choose({discrete, integrated}, PowerPreference::LowPower) == 1);
};

auto tTiesGoToTheEarlierAdapter =
    test("PowerPreference/tiesGoToTheEarlierAdapter") = []
{
    check(choose({discrete, discrete}, PowerPreference::HighPerformance) == 0);
    check(choose({integrated, integrated}, PowerPreference::LowPower) == 0);
};

auto tACpuAdapterIsTakenOnlyWhenNothingElseQualifies =
    test("PowerPreference/aCpuAdapterIsTakenOnlyWhenNothingElseQualifies") = []
{
    for (auto preference: {PowerPreference::SystemDefault,
                           PowerPreference::LowPower,
                           PowerPreference::HighPerformance})
    {
        check(choose({cpu}, preference) == 0);
        check(choose({cpu, integrated}, preference) == 1);
        check(choose({cpu, ineligibleDiscrete}, preference) == 0);
    }
};

auto tSoftwareFirstOverridesThePreference =
    test("PowerPreference/softwareFirstOverridesThePreference") = []
{
    check(choose({integrated, cpu, discrete}, PowerPreference::HighPerformance, true)
          == 1);
    check(choose({integrated, discrete}, PowerPreference::HighPerformance, true)
          == 1);
};

auto tAnIneligibleAdapterIsNeverChosen =
    test("PowerPreference/anIneligibleAdapterIsNeverChosen") = []
{
    check(choose({ineligibleDiscrete, integrated}, PowerPreference::HighPerformance)
          == 1);
    check(!choose({ineligibleDiscrete}, PowerPreference::SystemDefault));
    check(!choose({}, PowerPreference::SystemDefault));
};

auto tAVirtualGpuAloneIsChosen =
    test("PowerPreference/aVirtualGpuAloneIsChosen") = []
{
    for (auto preference: {PowerPreference::SystemDefault,
                           PowerPreference::LowPower,
                           PowerPreference::HighPerformance})
    {
        check(choose({virtualGpu}, preference) == 0);
        check(choose({cpu, virtualGpu}, preference) == 1);
    }
};

auto tTheEnvironmentValueParsesInAnyCase =
    test("PowerPreference/theEnvironmentValueParsesInAnyCase") = []
{
    check(parsePowerPreference("default") == PowerPreference::SystemDefault);
    check(parsePowerPreference("LOW") == PowerPreference::LowPower);
    check(parsePowerPreference(" High\n") == PowerPreference::HighPerformance);
    check(!parsePowerPreference("discrete"));
    check(!parsePowerPreference(""));
};

auto tTheEnvironmentOverridesTheSetter =
    test("PowerPreference/theEnvironmentOverridesTheSetter") = []
{
    {
        auto power = ScopedEnv {"EACP_GPU_POWER", "low"};
        check(getPowerPreference() == PowerPreference::LowPower);
    }
    {
        auto power = ScopedEnv {"EACP_GPU_POWER", "HIGH"};
        check(getPowerPreference() == PowerPreference::HighPerformance);
    }
    {
        auto power = ScopedEnv {"EACP_GPU_POWER", "fastest"};
        check(getPowerPreference() == PowerPreference::SystemDefault);
    }
    {
        auto power = ScopedEnv {"EACP_GPU_POWER", std::nullopt};
        check(getPowerPreference() == PowerPreference::SystemDefault);
    }
};
} // namespace PowerPreferenceTests
