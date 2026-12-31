#include "WasmJob.h"
#include "../Threads/EventLoop.h"
#include "../Threads/ThreadUtils.h"
#include "../Utils/Singleton.h"

#include <emscripten/emscripten.h>

#include <map>

extern "C"
{
    void eacp_web_wasm_module_compile(int id, const void* bytes, std::size_t size);
    void eacp_web_wasm_module_release(int id);

    void eacp_web_wasm_job_create(int id);
    void eacp_web_wasm_job_set_input(int id, const void* bytes, std::size_t size);
    void eacp_web_wasm_job_add_text(int id, const char* list, const char* text);
    void eacp_web_wasm_job_add_file(int id,
                                    const char* path,
                                    const void* bytes,
                                    std::size_t size);
    void eacp_web_wasm_job_start(int id, int moduleId, const char* workerScript);
    void eacp_web_wasm_job_release(int id);
}

namespace eacp::Processes
{
namespace
{
int nextWasmId()
{
    static auto last = 0;
    return ++last;
}

class WebWasmJob
{
public:
    explicit WebWasmJob(WasmJobOptions&& optionsToUse)
        : options(std::move(optionsToUse))
    {
        assert(Threads::isMainThread());
    }

    ~WebWasmJob() { registry().erase(id); }

    WebWasmJob(const WebWasmJob&) = delete;
    WebWasmJob& operator=(const WebWasmJob&) = delete;

    static std::shared_ptr<WebWasmJob> findRunning(int id)
    {
        auto found = registry().find(id);
        auto job = found != registry().end() ? found->second.lock() : nullptr;
        return job != nullptr && job->running ? job : nullptr;
    }

    static void start(const std::shared_ptr<WebWasmJob>& job, int moduleId)
    {
        registry()[job->id] = job;
        job->start(moduleId);
    }

    bool isRunning() const { return running; }

    bool stop()
    {
        if (!std::exchange(running, false))
            return false;

        eacp_web_wasm_job_release(id);
        return true;
    }

    void addOutput(std::string_view text, bool isError) const
    {
        const auto& report = isError ? options.onErrorOutput : options.onOutput;
        report(text);
    }

    void addFile(WasmJobFile file) { result.outputFiles.add(std::move(file)); }

    void exit(int exitCode)
    {
        result.exitCode = exitCode;
        finish(WasmJobStatus::exited);
    }

    void crash(const char* message, bool stackOverflowed)
    {
        result.crashMessage = message;
        result.stackOverflowed = stackOverflowed;
        finish(WasmJobStatus::crashed);
    }

    void finish(WasmJobStatus status)
    {
        running = false;
        result.status = status;
        options.onFinished(result);
    }

private:
    using Registry = std::map<int, std::weak_ptr<WebWasmJob>>;

    static Registry& registry() { return Singleton::getImmortal<Registry>(); }

    void addText(const char* list, const std::string& text) const
    {
        eacp_web_wasm_job_add_text(id, list, text.c_str());
    }

    void start(int moduleId)
    {
        eacp_web_wasm_job_create(id);
        eacp_web_wasm_job_set_input(id, options.input.data(), options.input.size());
        addText("args", options.programName);

        for (const auto& argument: options.arguments)
            addText("args", argument);

        for (const auto& [name, value]: options.environment)
            addText("environment", Strings::concat(name, "=", value));

        for (const auto& path: options.outputPaths)
            addText("outputs", path);

        for (const auto& [path, contents]: options.inputFiles)
            eacp_web_wasm_job_add_file(
                id, path.c_str(), contents.data(), contents.size());

        options.input = {};
        options.inputFiles = {};

        eacp_web_wasm_job_start(id, moduleId, options.workerScript.c_str());
    }

    const int id = nextWasmId();
    WasmJobOptions options;
    WasmJobResult result;
    bool running = true;
};
} // namespace

struct WasmModule::Native
{
    explicit Native(Span<const std::uint8_t> bytes)
    {
        assert(Threads::isMainThread());
        eacp_web_wasm_module_compile(id, bytes.data(), bytes.getSpan().size());
    }

    ~Native() { eacp_web_wasm_module_release(id); }

    Native(const Native&) = delete;
    Native& operator=(const Native&) = delete;

    const int id = nextWasmId();
};

struct WasmJob::Native : WebWasmJob
{
    using WebWasmJob::WebWasmJob;
};

bool canRunWasmJobs()
{
    return true;
}

WasmModule::WasmModule(Span<const std::uint8_t> bytes)
    : impl(std::make_shared<Native>(bytes))
{
}

WasmJob::WasmJob(const WasmModule& module, WasmJobOptions options)
    : impl(std::make_shared<Native>(std::move(options)))
{
    WebWasmJob::start(impl, module.impl->id);
}

WasmJob::~WasmJob()
{
    impl->stop();
}

bool WasmJob::isRunning() const
{
    return impl->isRunning();
}

void WasmJob::terminate()
{
    if (!impl->stop())
        return;

    Threads::callAsync(
        [weak = std::weak_ptr {impl}]
        {
            if (auto job = weak.lock())
                job->finish(WasmJobStatus::terminated);
        });
}
} // namespace eacp::Processes

extern "C"
{
    EMSCRIPTEN_KEEPALIVE void eacp_web_wasm_job_output(int id,
                                                       const char* text,
                                                       std::size_t size,
                                                       int isError)
    {
        using namespace eacp::Processes;

        if (auto job = WebWasmJob::findRunning(id))
            job->addOutput({text, size}, isError != 0);
    }

    EMSCRIPTEN_KEEPALIVE void eacp_web_wasm_job_output_file(int id,
                                                            const char* bytes,
                                                            std::size_t size,
                                                            const char* path)
    {
        using namespace eacp::Processes;

        if (auto job = WebWasmJob::findRunning(id))
            job->addFile({path, {bytes, size}});
    }

    EMSCRIPTEN_KEEPALIVE void eacp_web_wasm_job_exited(int id, int exitCode)
    {
        using namespace eacp::Processes;

        if (auto job = WebWasmJob::findRunning(id))
            job->exit(exitCode);
    }

    EMSCRIPTEN_KEEPALIVE void
        eacp_web_wasm_job_crashed(int id, const char* message, int stackOverflowed)
    {
        using namespace eacp::Processes;

        if (auto job = WebWasmJob::findRunning(id))
            job->crash(message, stackOverflowed != 0);
    }
}
