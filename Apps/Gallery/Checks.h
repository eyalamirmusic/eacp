#pragma once

#include <eacp/Core/Utils/Containers.h>
#include <eacp/Core/Utils/Time.h>

#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace eacp::Gallery
{
using CheckPrinter = std::function<void(bool passed, const std::string& line)>;

// What a passed line goes to Console::print with, a failed one Console::printError.
void printToConsole(bool passed, const std::string& line);

// Pass/fail checks a demo runs on itself, each printed as "ok    <what>" or
// "FAIL  <what>", and the exit code they add up to.
class Checks
{
public:
    explicit Checks(CheckPrinter printToUse = printToConsole);

    // Prints the line and counts a failure; returns passed
    bool expect(bool passed, std::string_view what);

    // Counts a failure without printing, for a caller printing its own table
    bool count(bool passed);

    // Prints "skip  <what>", counted as neither
    void skip(std::string_view what);

    int failureCount() const { return failures; }
    bool allPassed() const { return failures == 0; }
    int exitCode() const { return allPassed() ? 0 : 1; }

private:
    CheckPrinter print;
    int failures = 0;
};

struct CheckResult
{
    bool passed = false;
    std::string detail;
    bool skipped = false;
};

CheckResult pass(std::string detail);
CheckResult fail(std::string detail);
CheckResult skip(std::string detail);

using CheckDone = std::function<void(const CheckResult&)>;
using CheckStep = std::function<void(const CheckDone&)>;

// Asynchronous checks run one after another on the message thread. Each step
// is handed a done callback; its first call, or the step timeout, whichever
// comes first, prints "<name>: <detail>" through Checks and starts the next
// step. Nothing it schedules runs once the sequence is destroyed, and
// whileAlive gives a step's own callbacks the same guard.
class CheckSequence
{
public:
    using Finished = std::function<void(const Vector<std::string>& failedSteps)>;

    explicit CheckSequence(Time::MS stepTimeoutToUse,
                           Checks checksToUse = Checks {});
    ~CheckSequence();

    CheckSequence(const CheckSequence&) = delete;
    CheckSequence& operator=(const CheckSequence&) = delete;

    void add(std::string name, CheckStep step);
    void start(Finished onFinishedToUse);

    int size() const { return steps.size(); }

    template <typename Function>
    auto whileAlive(Function function) const
    {
        auto token = std::weak_ptr<bool> {alive};

        return [token, function](const auto&... args)
        {
            if (token.lock())
                function(args...);
        };
    }

private:
    struct NamedStep
    {
        std::string name;
        CheckStep run = [](const CheckDone& done)
        { done(Gallery::skip("no check")); };
    };

    void runNext();
    void finishStep(int index, const CheckResult& result);

    Time::MS stepTimeout;
    Checks checks;
    Vector<NamedStep> steps;
    Vector<std::string> failedSteps;
    Finished onFinished = [](const Vector<std::string>&) {};
    int current = 0;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
};
} // namespace eacp::Gallery
