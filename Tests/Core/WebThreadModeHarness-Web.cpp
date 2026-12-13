#include <eacp/Core/Core.h>
#include <eacp/Core/Utils/Format.h>

#include <atomic>

// Built twice (Tests/Core/CMakeLists.txt): WebThreadsHarness, linked THREADS,
// and WebNoThreadsHarness, linked as every other web executable is, from the
// same eacp-core. Exits 0 once the mode's contract held, else 1.
using namespace eacp;

namespace
{
std::atomic<bool> webThreadModeFailed {false};

void webThreadModeExpect(bool condition, const char* what)
{
    Console::print(Strings::format("{} {}", condition ? "ok  " : "FAIL", what));

    if (!condition)
        webThreadModeFailed = true;
}

void webThreadModeFinish()
{
    Apps::quit(webThreadModeFailed ? 1 : 0);
}
} // namespace

struct WebThreadModeHarness
{
    WebThreadModeHarness()
    {
        webThreadModeExpect(Threads::isMainThread(), "main() is the main thread");

        if (Platform::hasThreads())
            startWorker();
        else
            checkOneThread();
    }

    void startWorker()
    {
        Console::print("mode: threads");
        worker.start(
            []
            {
                webThreadModeExpect(!Threads::isMainThread(),
                                    "the worker is not the main thread");

                Threads::callAfter(Time::MS {50},
                                   []
                                   {
                                       webThreadModeExpect(
                                           Threads::isMainThread(),
                                           "a worker's callAfter runs on main");
                                       webThreadModeFinish();
                                   });

                Threads::callAsync(
                    []
                    {
                        webThreadModeExpect(Threads::isMainThread(),
                                            "a worker's callAsync runs on main");
                        webThreadModeExpect(Threads::isEventLoopRunning(),
                                            "the loop sees it");
                    });
            });
    }

    void checkOneThread()
    {
        Console::print("mode: one thread");
        auto ran = std::make_shared<bool>(false);
        worker.start([ran] { *ran = true; });
        webThreadModeExpect(!*ran && !worker.isJoinable(), "Thread::start refuses");

        Threads::launch(
            []
            {
                webThreadModeExpect(Threads::isMainThread(),
                                    "launch falls back to the main loop");
                webThreadModeFinish();
            });
    }

    Threads::Thread worker;
};

int main()
{
    return Apps::run<WebThreadModeHarness>();
}
