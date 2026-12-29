#include "Common.h"

#include <iostream>

namespace
{
int argCount = 0;
char** argValues = nullptr;

void printSkippedTests()
{
    for (auto& test: VideoTests::skippedTests())
        std::cout << "  SKIP  " << test.name << " (" << test.reason << ")\n";
}

void runTests()
{
    auto runsWholeSuite = argCount <= 1;

    if (runsWholeSuite)
        printSkippedTests();

    eacp::Apps::setReturnValue(nano::run(argCount, argValues));
}
} // namespace

int main(int argc, char* argv[])
{
    argCount = argc;
    argValues = argv;

    eacp::Apps::getAppEnvironment().headless = true;

    return eacp::Apps::run(runTests);
}
