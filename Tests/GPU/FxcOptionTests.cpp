#include "CodegenCommon.h"

#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/GPU/Shader/Fxc.h>
#include <eacp/GPU/ShaderCompiler/ShaderCompiler.h>

#include <array>
#include <optional>

// The run-time FXC level: its names, the app's choice, the environment's
// override and the line an unreadable override logs. Portable, since an app
// sets the level on every platform and only D3D12 reads it.

namespace FxcOptionTests
{
using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using Fxc::Optimization;

constexpr auto everyLevel = std::array {Optimization::standard,
                                        Optimization::skip,
                                        Optimization::level0,
                                        Optimization::level1,
                                        Optimization::level2,
                                        Optimization::level3};

// The environment variable as the case wants it, and the app's level back at
// the default, both put back afterwards.
struct ScopedOverride
{
    explicit ScopedOverride(std::optional<std::string_view> value)
        : previous(getEnv(Fxc::environmentVariable))
    {
        if (value)
            setEnv(Fxc::environmentVariable, *value);
        else
            unsetEnv(Fxc::environmentVariable);
    }

    ~ScopedOverride()
    {
        Fxc::setOptimization(Optimization::standard);

        if (previous)
            setEnv(Fxc::environmentVariable, *previous);
        else
            unsetEnv(Fxc::environmentVariable);
    }

    ScopedOverride(const ScopedOverride&) = delete;
    ScopedOverride& operator=(const ScopedOverride&) = delete;

    std::optional<std::string> previous;
};

struct LogCapture
{
    LogCapture() { setLogFile(file.path().str()); }

    ~LogCapture() { setLogFile({}); }

    LogCapture(const LogCapture&) = delete;
    LogCapture& operator=(const LogCapture&) = delete;

    std::string read() const { return Files::readFile(file.path()); }

    TemporaryFile file {".log"};
};

auto tNamesRoundTrip = test("FxcOption/everyLevelParsesFromItsName") = []
{
    for (auto level: everyLevel)
    {
        const auto name = Fxc::optimizationName(level);

        check(Fxc::parseOptimization(name) == level, name);
        check(contains(Fxc::acceptedNames(), name), name);
    }

    check(Fxc::optimizationName(Optimization::standard) == "default");
    check(Fxc::optimizationName(Optimization::skip) == "skip");
    check(Fxc::optimizationName(Optimization::level3) == "3");
};

auto tRefusesOtherNames = test("FxcOption/refusesWhatNamesNoLevel") = []
{
    for (auto name: {"", "Default", "SKIP", "4", "-1", "O3", "fast", " skip"})
        check(!Fxc::parseOptimization(name), name);
};

auto tTheAppChooses = test("FxcOption/theAppsLevelStandsWithoutTheEnvironment") = []
{
    const auto scope = ScopedOverride {std::nullopt};

    check(Fxc::getOptimization() == Optimization::standard);

    Fxc::setOptimization(Optimization::skip);
    check(Fxc::getOptimization() == Optimization::skip);

    Fxc::setOptimization(Optimization::level1);
    check(Fxc::getOptimization() == Optimization::level1);
};

auto tTheEnvironmentOverrides =
    test("FxcOption/theEnvironmentOverridesTheAppsLevel") = []
{
    const auto scope = ScopedOverride {"skip"};

    Fxc::setOptimization(Optimization::level3);
    check(Fxc::getOptimization() == Optimization::skip);
};

auto tAnUnreadableOverrideIsLogged =
    test("FxcOption/anUnreadableOverrideLogsTheAcceptedNamesAndIsIgnored") = []
{
    const auto scope = ScopedOverride {"fastest"};
    const auto log = LogCapture {};

    Fxc::setOptimization(Optimization::level2);

    check(Fxc::getOptimization() == Optimization::level2);

    const auto text = log.read();
    check(contains(text, "EACP_FXC_OPTIMIZATION='fastest'"), text);
    check(contains(text, "default, skip, 0, 1, 2 or 3"), text);
};

auto tTheBuildKeepsItsOwnLevel =
    test("FxcOption/theBuildsLevelIsNotTheRuntimes") = []
{
    const auto scope = ScopedOverride {"skip"};

    Fxc::setOptimization(Optimization::skip);

    check(ShaderCompiler::Options {}.fxcOptimization == Optimization::standard);
};
} // namespace FxcOptionTests
