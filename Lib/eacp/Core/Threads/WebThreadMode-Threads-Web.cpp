#include "WebThreadMode-Web.h"
#include "../Platform/Platform.h"

#include <emscripten/proxying.h>
#include <emscripten/threading.h>

#include <emscripten/em_js.h>

#include <memory>

// The threaded answers, linked only into executables built with -pthread
// (eacp-web-threads), where they replace eacp-core's weak one-thread ones.

// A page stays open by itself; node exits once its main thread has nothing
// pending, so a referenced interval holds it until the runtime exits.
// clang-format off
EM_JS_DEPS(eacpWebHoldNodeOpen, "$addOnExit");

EM_JS(void, eacpWebHoldNodeOpen, (), {
    if (typeof process !== "object" || Module["eacpHoldOpen"])
        return;

    Module["eacpHoldOpen"] = setInterval(function() {}, 1 << 30);
    addOnExit(function() { clearInterval(Module["eacpHoldOpen"]); });
});
// clang-format on

namespace eacp
{
namespace
{
void webThreadModeRunHandedOff(void* argument)
{
    auto func = std::unique_ptr<Callback> {static_cast<Callback*>(argument)};
    (*func)();
}
} // namespace

bool Platform::webHasThreads()
{
    return true;
}

bool Threads::WebThreadMode::isMainThread()
{
    return emscripten_is_main_runtime_thread();
}

void Threads::WebThreadMode::runOnMainThread(Callback func)
{
    auto* handedOff = new Callback {std::move(func)};

    if (!emscripten_proxy_async(emscripten_proxy_get_system_queue(),
                                emscripten_main_runtime_thread_id(),
                                webThreadModeRunHandedOff,
                                handedOff))
    {
        delete handedOff;
    }
}

void Threads::WebThreadMode::holdRootLoopOpen()
{
    eacpWebHoldNodeOpen();
}
} // namespace eacp
