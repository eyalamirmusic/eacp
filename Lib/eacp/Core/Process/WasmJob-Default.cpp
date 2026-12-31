#include "WasmJob.h"
#include "../Threads/EventLoop.h"

namespace eacp::Processes
{
struct WasmModule::Native
{
};

struct WasmJob::Native
{
    std::function<void(const WasmJobResult&)> onFinished;
    WasmJobResult result;
    bool running = true;
};

bool canRunWasmJobs()
{
    return false;
}

WasmModule::WasmModule(Span<const std::uint8_t>) {}

WasmJob::WasmJob(const WasmModule&, WasmJobOptions options)
    : impl(std::make_shared<Native>())
{
    impl->onFinished = std::move(options.onFinished);
    impl->result.status = WasmJobStatus::crashed;
    impl->result.crashMessage = "WebAssembly jobs run only on the web";

    Threads::callAsync(
        [weak = std::weak_ptr {impl}]
        {
            if (auto job = weak.lock())
            {
                job->running = false;
                job->onFinished(job->result);
            }
        });
}

WasmJob::~WasmJob() = default;

bool WasmJob::isRunning() const
{
    return impl->running;
}

void WasmJob::terminate()
{
    if (!std::exchange(impl->running, false))
        return;

    impl->result.status = WasmJobStatus::terminated;
    impl->result.crashMessage.clear();
}
} // namespace eacp::Processes
