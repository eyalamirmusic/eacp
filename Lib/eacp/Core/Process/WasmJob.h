#pragma once

#include "Process.h"

namespace eacp::Processes
{
bool canRunWasmJobs();

// Compiles once, in the background. Copies share the compiled module.
class WasmModule
{
public:
    explicit WasmModule(Span<const std::uint8_t> bytes);

private:
    friend class WasmJob;

    struct Native;
    std::shared_ptr<Native> impl;
};

struct WasmJobFile
{
    std::string path;
    std::string contents;
};

enum class WasmJobStatus
{
    exited,
    crashed,
    terminated
};

struct WasmJobResult
{
    WasmJobStatus status = WasmJobStatus::exited;

    int exitCode = -1;

    // Those of WasmJobOptions::outputPaths that exist after an exit.
    Vector<WasmJobFile> outputFiles;

    std::string crashMessage;
    bool stackOverflowed = false;
};

struct WasmJobOptions
{
    std::string programName = "program";
    Vector<std::string> arguments;
    Vector<EnvironmentVariable> environment;

    // All of stdin.
    std::string input;

    // Relative paths start at the root, which is also the working directory.
    Vector<WasmJobFile> inputFiles;
    Vector<std::string> outputPaths;

    // JavaScript source that runs in the worker in place of eacp's own WASI,
    // for a module of another kind; see Docs/Web.md, "WebAssembly jobs".
    std::string workerScript;

    // Whole UTF-8 characters, as the program writes them.
    std::function<void(std::string_view)> onOutput = [](std::string_view) {};
    std::function<void(std::string_view)> onErrorOutput = [](std::string_view) {};

    // Called once, never from within the constructor or terminate().
    std::function<void(const WasmJobResult&)> onFinished =
        [](const WasmJobResult&) {};
};

// Runs a module in a web worker of its own. Main thread only, callbacks
// included; destroying the job, also from a callback, ends it silently.
class WasmJob
{
public:
    WasmJob(const WasmModule& module, WasmJobOptions options);
    ~WasmJob();

    WasmJob(const WasmJob&) = delete;
    WasmJob& operator=(const WasmJob&) = delete;

    [[nodiscard]] bool isRunning() const;
    void terminate();

private:
    struct Native;
    std::shared_ptr<Native> impl;
};
} // namespace eacp::Processes
