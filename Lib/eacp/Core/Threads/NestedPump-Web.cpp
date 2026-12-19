#include "EventLoop-Web.h"

extern "C"
{
    void eacp_web_wake_from_script();
    void eacp_web_wait_in_script(double timeoutMs);
    void eacp_web_watch_for_main_returning(bool* running);
}

namespace
{
struct MainStack
{
    MainStack() { eacp_web_watch_for_main_returning(&running); }

    bool running = true;
};

MainStack& getMainStack()
{
    static auto stack = MainStack {};
    return stack;
}

[[maybe_unused]] auto& mainStackWatched = getMainStack();
} // namespace

extern "C"
{
    bool eacpWebHasNestedPump()
    {
        return true;
    }

    bool eacpWebCanSuspend()
    {
        return getMainStack().running;
    }

    void eacpWebSuspendUntilWoken(double timeoutMs)
    {
        auto& stack = getMainStack();
        stack.running = false;
        eacp_web_wait_in_script(timeoutMs);
        stack.running = true;
    }

    void eacpWebWakeSuspended()
    {
        eacp_web_wake_from_script();
    }
}
