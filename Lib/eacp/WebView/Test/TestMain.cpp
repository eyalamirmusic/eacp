#include "TestApp.h"
#include "TestCrashGuard.h"
#include <eacp/Core/App/App.h>
#include <eacp/Network/IPC/Lock.h>

#include <cstdlib>
#include <iostream>
#include <memory>

#include <NanoTest/NanoTest.h>

namespace
{

constexpr auto webViewTestLockName = "com.eacp.webview-tests";
constexpr auto webViewTestLockTimeout = eacp::Time::MS {5 * 60 * 1000};

int gExitCode = 0;

[[noreturn]] void exitWithLockFailure(const std::string& reason)
{
    std::cerr << "WebView tests: cannot take the '" << webViewTestLockName
              << "' lock: " << reason << std::endl;
    std::exit(2);
}

struct ExclusiveRun
{
    ExclusiveRun()
        : lock(makeLock())
        , guard(*lock, webViewTestLockTimeout)
    {
        if (!guard)
            exitWithLockFailure("another WebView test process held it for "
                                "longer than 5 minutes");
    }

    static std::unique_ptr<eacp::IPC::Lock> makeLock()
    {
        try
        {
            return std::make_unique<eacp::IPC::Lock>(webViewTestLockName);
        }
        catch (const eacp::IPC::Error& error)
        {
            exitWithLockFailure(error.what());
        }
    }

    std::unique_ptr<eacp::IPC::Lock> lock;
    eacp::IPC::ScopedLock guard;
};

nano::RunOptions parseRunOptions()
{
    auto& args = eacp::Apps::getAppEnvironment().commandLineArgs;
    auto opts = nano::RunOptions {};

    for (auto i = 1; i < args.size(); ++i)
    {
        if (args[i] == "--list-tests")
            opts.listTests = true;
        else if (args[i] == "--test" && i + 1 < args.size())
            opts.test = args[++i];
        else if (args[i] == "--test-group" && i + 1 < args.size())
            opts.group = args[++i];
    }

    return opts;
}

struct TestRunner
{
    TestRunner()
    {
        auto options = parseRunOptions();

        if (!options.listTests)
            exclusiveRun = std::make_unique<ExclusiveRun>();

        gExitCode = nano::run(options);

        eacp::WebView::Test::markTestShutdown(gExitCode);
        eacp::WebView::Test::shutdownTestApps();
        eacp::Apps::quit();
    }

    std::unique_ptr<ExclusiveRun> exclusiveRun;
};

} // namespace

int main(int argc, char* argv[])
{
    eacp::WebView::Test::installShutdownCrashGuard();

    eacp::Apps::getAppEnvironment().headless = true;

    eacp::Apps::run<TestRunner>(argc, argv);
    return gExitCode;
}
