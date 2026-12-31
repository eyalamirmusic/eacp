#include "Program.h"

#include <optional>

// Built twice, as every app is and linked THREADS, with no nested pump: one
// job ends by itself, a second is terminated in its endless loop, and a third
// is still running when the app quits. Exits 0 once the first two reported.
using namespace eacp;
using namespace eacp::Processes;

namespace
{
constexpr auto programExitCode = 7;

WasmJobOptions wasmHarnessBehaviour(const std::string& name)
{
    auto options = WasmJobOptions {};
    options.arguments = {name};
    return options;
}

void wasmHarnessExpect(bool condition, const char* what)
{
    Console::print(Strings::concat(condition ? "ok  " : "FAIL ", what));

    if (!condition)
        Apps::quit(1);
}
} // namespace

struct WasmJobHarness
{
    WasmJobHarness()
    {
        auto options = wasmHarnessBehaviour("split");
        options.onFinished = [this](const WasmJobResult& result)
        {
            wasmHarnessExpect(result.exitCode == programExitCode, "a job exits");
            startEndless();
        };

        job.emplace(program, std::move(options));
    }

    void startEndless()
    {
        auto options = wasmHarnessBehaviour("loop");
        options.onOutput = [this](std::string_view) { job->terminate(); };
        options.onFinished = [this](const WasmJobResult& result)
        {
            wasmHarnessExpect(result.status == WasmJobStatus::terminated,
                              "an endless job is terminated");
            quitWhileRunning();
        };

        job.emplace(program, std::move(options));
    }

    void quitWhileRunning()
    {
        auto options = wasmHarnessBehaviour("loop");
        options.onOutput = [](std::string_view) { Apps::quit(0); };
        job.emplace(program, std::move(options));
    }

    WasmModule program = compileWasmJobProgram();
    std::optional<WasmJob> job;
};

int main()
{
    return Apps::run<WasmJobHarness>();
}
