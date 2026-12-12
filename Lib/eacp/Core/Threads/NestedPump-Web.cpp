#include "EventLoop-Web.h"

#include <emscripten/em_js.h>

// clang-format off
EM_JS(void, eacpWebWakeFromScript, (), {
    var waiter = Module["eacpPumpWaiter"];
    if (waiter) {
        Module["eacpPumpWaiter"] = null;
        waiter();
    } else {
        Module["eacpPumpWakePending"] = true;
    }
});

EM_ASYNC_JS(void, eacpWebWaitInScript, (double timeoutMs), {
    if (Module["eacpPumpWakePending"]) {
        Module["eacpPumpWakePending"] = false;
        return;
    }
    await new Promise(function(resolve) {
        var timer = null;
        var finish = function() {
            Module["eacpPumpWaiter"] = null;
            if (timer !== null)
                clearTimeout(timer);
            resolve();
        };
        if (timeoutMs >= 0)
            timer = setTimeout(finish, timeoutMs);
        Module["eacpPumpWaiter"] = finish;
    });
});

EM_JS_DEPS(eacpWebMainStack, "$addOnPostRun");

// Written straight to memory: the runtime may have exited with main(), and
// then no export can be called.
EM_JS(void, eacpWebWatchForMainReturning, (bool* running), {
    addOnPostRun(function() { HEAP8[running] = 0; });
});
// clang-format on

namespace
{
// Only main() is a JSPI promising export. Every other way into the program -
// a DOM event, an animation frame, a timeout, a promise's callback - runs on
// a stack of its own, and suspending there throws a SuspendError that aborts
// the program. One thread runs at a time, so the code running is main()'s
// exactly while main() is neither suspended nor returned: from the start,
// and again each time one of its suspensions resumes.
struct MainStack
{
    MainStack() { eacpWebWatchForMainReturning(&running); }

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
        eacpWebWaitInScript(timeoutMs);
        stack.running = true;
    }

    void eacpWebWakeSuspended()
    {
        eacpWebWakeFromScript();
    }
}
