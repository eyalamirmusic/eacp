#include "Common.h"

namespace
{
int argCount = 0;
char** argValues = nullptr;

void runTests()
{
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
