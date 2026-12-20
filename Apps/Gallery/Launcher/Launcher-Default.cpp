#include "Launcher.h"
#include "LauncherWindows.h"
#include "SelfTest.h"

#include <eacp/Core/App/App.h>
#include <eacp/Core/App/AppEnvironment.h>

namespace eacp::Gallery
{
int runLauncher(Span<const Demo> demos, int argc, char** argv)
{
    auto first = argc > 1 ? std::string_view {argv[1]} : std::string_view {};

    if (first == "--self-test-child")
        return runSelfTestChild(argc, argv);

    Apps::setCommandLineArgs(argc, argv);

    if (first == "--self-test")
        return Apps::runConsole([demos] { return runSelfTest(demos); });

    return Apps::run<LauncherApp>(demos);
}
} // namespace eacp::Gallery
