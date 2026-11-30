// Subprocess harness for AppTerminationTests: quits a running app via
// terminate: or Apps::quit(returnValue) and reports whether run<T>()
// unwound. main() returns run<T>()'s value so the parent can check the
// process exit code.
#include <eacp/Core/Core.h>

#import <Cocoa/Cocoa.h>

#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace
{
struct TerminatingApp
{
    TerminatingApp()
    {
        eacp::Threads::callAsync([] { [NSApp terminate:nil]; });
    }

    ~TerminatingApp()
    {
        std::puts("app-destroyed");
        std::fflush(stdout);
    }
};

struct QuitWithCodeApp
{
    QuitWithCodeApp() { eacp::Apps::quit(42); }

    ~QuitWithCodeApp()
    {
        std::puts("app-destroyed");
        std::fflush(stdout);
    }
};

// A tray-resident app's answer to Cmd+Q / Dock ▸ Quit: refuse, stay up, and
// leave the tray's own Quit — Apps::quit(), which bypasses the handler — as
// the real exit. Standing in for that click from inside the handler is also
// the proof it bypasses: a quit() that re-entered here would never return.
struct RefusingQuitApp
{
    RefusingQuitApp()
    {
        eacp::Apps::setQuitHandler(
            []
            {
                std::puts("quit-refused");
                std::fflush(stdout);
                eacp::Apps::quit();
                return false;
            });

        eacp::Threads::callAsync([] { [NSApp terminate:nil]; });
    }

    ~RefusingQuitApp()
    {
        std::puts("app-destroyed");
        std::fflush(stdout);
    }
};

int runHarnessApp(int argc, char* argv[])
{
    if (argc > 1 && std::string_view(argv[1]) == "quit-code")
        return eacp::Apps::run<QuitWithCodeApp>();

    if (argc > 1 && std::string_view(argv[1]) == "refuse-quit")
        return eacp::Apps::run<RefusingQuitApp>();

    return eacp::Apps::run<TerminatingApp>();
}
} // namespace

int main(int argc, char* argv[])
{
    eacp::Threads::launch(
        []
        {
            eacp::Time::sleepMS(15000);
            std::_Exit(3);
        },
        {.name = "Exit Watchdog", .joinAtShutdown = false});

    auto exitCode = runHarnessApp(argc, argv);

    std::puts("run-returned");
    std::fflush(stdout);
    return exitCode;
}
