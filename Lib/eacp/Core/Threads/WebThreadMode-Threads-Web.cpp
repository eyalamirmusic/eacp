#include "WebThreadMode-Web.h"
#include "../Platform/Platform.h"

#include <emscripten/proxying.h>
#include <emscripten/threading.h>

#include <memory>

extern "C"
{
    void eacp_web_hold_node_open();
}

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
    eacp_web_hold_node_open();
}
} // namespace eacp
