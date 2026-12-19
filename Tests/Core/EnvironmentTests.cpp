#include "Common.h"

#include <eacp/Core/Utils/Environment.h>
#include <eacp/TestSupport/Stress.h>

#if !defined(_WIN32)
#include <eacp/Core/Utils/Environment-Posix.h>
#endif

#include <atomic>
#include <set>

using namespace nano;
using namespace eacp;

namespace
{
constexpr auto variablesWrittenPerRound = 64;
constexpr auto maximumWriteRounds = 5000;
constexpr auto writeTimeBudget = Time::MS {200};
constexpr auto variableNamePrefix = "EACP_ENVIRONMENT_RACE_";
constexpr auto unsetVariableName = "EACP_ENVIRONMENT_RACE_NEVER_SET";
constexpr auto flagVariableName = "EACP_ENVIRONMENT_FLAG_UNDER_TEST";

std::string getRaceVariableName(int index)
{
    return Strings::concat(variableNamePrefix, index);
}

// Each race variable once, and at most the one being rotated missing.
bool isConsistentEnvironmentSnapshot()
{
#if defined(_WIN32)
    return true;
#else
    auto raceEntries = std::set<std::string> {};
    auto raceEntryCount = 0;

    for (auto& entry: copyEnvironmentEntries())
    {
        if (entry.starts_with(variableNamePrefix))
        {
            raceEntries.insert(entry);
            ++raceEntryCount;
        }
    }

    return std::ssize(raceEntries) == raceEntryCount
           && raceEntryCount >= variablesWrittenPerRound - 1;
#endif
}

constexpr auto scopedVariableName = "EACP_ENVIRONMENT_SCOPED_UNDER_TEST";

std::optional<bool> readFlagAs(std::optional<std::string_view> value)
{
    const auto scoped = ScopedEnv {flagVariableName, value};

    auto result = getEnvBool(flagVariableName);
    check(getEnvFlag(flagVariableName) == result.value_or(false));
    return result;
}
} // namespace

auto tEnvironmentScopedSetsAndPutsBackUnset =
    test("Environment/ScopedEnv sets a variable and unsets it again") = []
{
    unsetEnv(scopedVariableName);

    {
        const auto scoped = ScopedEnv {scopedVariableName, "inside"};
        check(getEnv(scopedVariableName) == "inside");
    }

    check(getEnv(scopedVariableName) == std::nullopt);
};

auto tEnvironmentScopedPutsBackTheOldValue =
    test("Environment/ScopedEnv puts back the value it replaced") = []
{
    const auto outer = ScopedEnv {scopedVariableName, "outer"};

    {
        const auto inner = ScopedEnv {scopedVariableName, "inner"};
        check(getEnv(scopedVariableName) == "inner");
    }

    check(getEnv(scopedVariableName) == "outer");

    {
        const auto removed = ScopedEnv {scopedVariableName, std::nullopt};
        check(getEnv(scopedVariableName) == std::nullopt);
    }

    check(getEnv(scopedVariableName) == "outer");
};

auto tEnvironmentFlagUnsetOrEmptyIsNone =
    test("Environment/a flag that is unset or empty reads as none") = []
{
    check(readFlagAs(std::nullopt) == std::nullopt);
    check(readFlagAs("") == std::nullopt);
    check(readFlagAs("   ") == std::nullopt);
};

auto tEnvironmentFlagReadsOnWords =
    test("Environment/a flag reads 1, true, yes and on as true") = []
{
    for (auto value: {"1", "true", "yes", "on", "TRUE", "True", "yEs", "ON"})
        check(readFlagAs(value) == true);
};

auto tEnvironmentFlagReadsOffWords =
    test("Environment/a flag reads 0, false, no and off as false") = []
{
    for (auto value: {"0", "false", "no", "off", "FALSE", "False", "nO", "Off"})
        check(readFlagAs(value) == false);
};

auto tEnvironmentFlagIgnoresSurroundingWhitespace =
    test("Environment/a flag ignores whitespace around its value") = []
{
    check(readFlagAs(" 1") == true);
    check(readFlagAs("true ") == true);
    check(readFlagAs("\t0\n") == false);
    check(readFlagAs("  off  ") == false);
};

auto tEnvironmentFlagRejectsGarbage =
    test("Environment/a flag that is none of the words reads as none") = []
{
    for (auto value: {"2", "-1", "maybe", "enabled", "1 0", "t", "yess"})
        check(readFlagAs(value) == std::nullopt);
};

// Unsetting a variable moves the environ entries after it, and setting one may
// reallocate the array, so an unserialised walk on another thread skips or
// repeats entries, or reads a freed array.
auto tEnvironmentReadsWhileAnotherThreadWrites =
    test("Environment/readsWhileAnotherThreadWrites") = []
{
    if (!Platform::hasThreads())
        return;

    for (auto index = 0; index < variablesWrittenPerRound; ++index)
        setEnv(getRaceVariableName(index), "1");

    auto readerStarted = std::atomic {false};
    auto writerFinished = std::atomic {false};
    auto reads = 0;
    auto missingReads = 0;
    auto inconsistentSnapshots = 0;

    auto reader =
        Threads::Thread {[&]
                         {
                             while (!writerFinished.load())
                             {
                                 ++reads;

                                 if (!getEnv(unsetVariableName).has_value())
                                     ++missingReads;

                                 if (!isConsistentEnvironmentSnapshot())
                                     ++inconsistentSnapshots;

                                 readerStarted = true;
                             }
                         }};

    while (!readerStarted.load())
        Threads::yieldCurrentThread();

    const auto deadline = Time::Deadline {writeTimeBudget};
    const auto fullStress = Testing::isFullStress();

    for (auto round = 0;
         round < maximumWriteRounds && (fullStress || !deadline.expired());
         ++round)
    {
        for (auto index = 0; index < variablesWrittenPerRound; ++index)
        {
            unsetEnv(getRaceVariableName(index));
            setEnv(getRaceVariableName(index), "1");
        }
    }

    writerFinished = true;
    reader.join();

    for (auto index = 0; index < variablesWrittenPerRound; ++index)
        unsetEnv(getRaceVariableName(index));

    check(missingReads == reads);
    check(inconsistentSnapshots == 0);
};

// The parent hands the child a non-ASCII value through the process environment;
// the child reads it with getEnvValue (EACP_CONSOLE_HARNESS_ARGV0 becomes its
// program name) and prints it back in its error line. The web has no harness,
// since it starts no children.
#if defined(EACP_CONSOLE_HARNESS)
auto tEnvironmentNonAsciiReachesAChild =
    test("Environment/a non-ASCII value reaches getEnv in a child as UTF-8") = []
{
    const auto text = std::u8string {u8"\u00dcn\u00efc\u00f8d\u00e9-\u65e5\u672c"};
    const auto name = std::string {text.begin(), text.end()};

    auto options = Processes::ProcessOptions {};
    options.executable = EACP_CONSOLE_HARNESS;
    options.arguments = {"--throw"};
    options.environment.add(
        {"EACP_CONSOLE_HARNESS_ARGV0", "some/dir/" + name + ".exe"});
    auto result = Processes::run(std::move(options));

    auto errorOutput = result.errorOutput;
    std::erase(errorOutput, '\r');

    check(result.exitCode == 1);
    check(errorOutput == name + ": boom\n");
};
#endif
