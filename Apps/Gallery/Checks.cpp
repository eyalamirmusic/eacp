#include "Checks.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Strings.h>

namespace eacp::Gallery
{
void printToConsole(bool passed, const std::string& line)
{
    if (passed)
        Console::print(line);
    else
        Console::printError(line);
}

Checks::Checks(CheckPrinter printToUse)
    : print(std::move(printToUse))
{
}

bool Checks::expect(bool passed, std::string_view what)
{
    print(passed, Strings::concat(passed ? "ok    " : "FAIL  ", what));
    return count(passed);
}

bool Checks::count(bool passed)
{
    if (!passed)
        ++failures;

    return passed;
}

void Checks::skip(std::string_view what)
{
    print(true, Strings::concat("skip  ", what));
}

CheckResult pass(std::string detail)
{
    return {true, std::move(detail)};
}

CheckResult fail(std::string detail)
{
    return {false, std::move(detail)};
}

CheckResult skip(std::string detail)
{
    return {true, std::move(detail), true};
}

CheckSequence::CheckSequence(Time::MS stepTimeoutToUse, Checks checksToUse)
    : stepTimeout(stepTimeoutToUse)
    , checks(std::move(checksToUse))
{
}

CheckSequence::~CheckSequence()
{
    *alive = false;
}

void CheckSequence::add(std::string name, CheckStep step)
{
    steps.add({std::move(name), std::move(step)});
}

void CheckSequence::start(Finished onFinishedToUse)
{
    onFinished = std::move(onFinishedToUse);
    runNext();
}

void CheckSequence::runNext()
{
    if (current == steps.size())
        return onFinished(failedSteps);

    auto index = current;
    auto finish = [this, index](const CheckResult& result)
    { finishStep(index, result); };
    auto expire = [this, index]
    {
        finishStep(
            index,
            fail(Strings::format("no answer within {} ms", stepTimeout.count)));
    };

    Threads::callAfter(stepTimeout, whileAlive(expire));
    steps[index].run(whileAlive(finish));
}

void CheckSequence::finishStep(int index, const CheckResult& result)
{
    if (index != current)
        return;

    const auto& name = steps[index].name;
    auto line =
        result.detail.empty() ? name : Strings::concat(name, ": ", result.detail);

    if (result.skipped)
        checks.skip(line);
    else if (!checks.expect(result.passed, line))
        failedSteps.add(name);

    ++current;
    Threads::callAsync(whileAlive([this] { runNext(); }));
}
} // namespace eacp::Gallery
