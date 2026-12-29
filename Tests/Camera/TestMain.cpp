#include "Common.h"

#include <iostream>

namespace
{
int argCount = 0;
char** argValues = nullptr;
int exitCode = 0;

void runTests()
{
    auto runsWholeSuite = argCount <= 1;

    if (runsWholeSuite)
        for (const auto& test: CameraTests::skippedTests())
            std::cout << "  SKIP  " << test.name << " (" << test.reason << ")\n";

    exitCode = nano::run(argCount, argValues);
}
} // namespace

int main(int argc, char* argv[])
{
    argCount = argc;
    argValues = argv;

    eacp::Apps::getAppEnvironment().headless = true;

    eacp::Apps::run(runTests);
    return exitCode;
}
