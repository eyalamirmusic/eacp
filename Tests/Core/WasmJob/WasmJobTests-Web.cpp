#include "Program.h"

#include <NanoTest/NanoTest.h>

#include <optional>

using namespace nano;

namespace WasmJobTests
{
using namespace eacp;
using namespace eacp::Processes;

constexpr auto bound = Time::MS {20000};

constexpr std::uint8_t moduleAnswering42[] = {
    0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00, 0x01, 0x05, 0x01, 0x60, 0x00,
    0x01, 0x7f, 0x03, 0x02, 0x01, 0x00, 0x07, 0x0a, 0x01, 0x06, 'a',  'n',  's',
    'w',  'e',  'r',  0x00, 0x00, 0x0a, 0x06, 0x01, 0x04, 0x00, 0x41, 0x2a, 0x0b};

WasmJobOptions behaviour(const std::string& name)
{
    auto options = WasmJobOptions {};
    options.arguments = {name};
    return options;
}

struct RecordedJob
{
    RecordedJob(const WasmModule& module, WasmJobOptions options)
    {
        options.onOutput = [this](std::string_view text)
        {
            outputs.add(std::string {text});
            output += text;
        };
        options.onErrorOutput = [this](std::string_view text) { errors += text; };
        options.onFinished = [this](const WasmJobResult& finished)
        {
            ++timesFinished;
            result = finished;
        };

        job.emplace(module, std::move(options));
    }

    bool waitForOutput(std::string_view expected)
    {
        return Threads::runEventLoopUntil([&] { return output == expected; }, bound);
    }

    const WasmJobResult& wait()
    {
        check(Threads::runEventLoopUntil([&] { return timesFinished > 0; }, bound));
        return result;
    }

    std::optional<WasmJob> job;
    Vector<std::string> outputs;
    std::string output;
    std::string errors;
    WasmJobResult result;
    int timesFinished = 0;
};

void waitForStrayCallbacks()
{
    Threads::runEventLoopUntil([] { return false; }, Time::MS {200});
}

auto tExitCode = test("WasmJob/reportsTheExitCodeAndBothStreams") = []
{
    auto job = RecordedJob {compileWasmJobProgram(), behaviour("split")};
    check(job.job->isRunning());
    check(job.timesFinished == 0);

    const auto& result = job.wait();
    check(result.status == WasmJobStatus::exited);
    check(result.exitCode == 7);
    check(job.output == "h\xc3\xa9!");
    check(job.errors == "error text");
    check(!job.job->isRunning());
};

auto tWholeCharacters = test("WasmJob/outputSplitsNoCharacter") = []
{
    auto job = RecordedJob {compileWasmJobProgram(), behaviour("split")};
    job.wait();
    check(job.outputs == Vector<std::string> {"h", "\xc3\xa9!"});
};

auto tInputs = test("WasmJob/passesArgumentsEnvironmentAndInput") = []
{
    auto options = behaviour("print");
    options.programName = "name";
    options.arguments.add("two words");
    options.arguments.add("");
    options.environment = {{"OTHER", "1"}, {"NAME", "v\xc3\xa4lue"}};
    options.input = "line one\nline two";

    auto job = RecordedJob {compileWasmJobProgram(), std::move(options)};
    job.wait();
    check(job.output
          == "[name][print][two words][][v\xc3\xa4lue]line one\nline two");
};

auto tFiles = test("WasmJob/readsInputFilesAndReturnsOutputFiles") = []
{
    const auto bytes = std::string {"a\0\xff\n", 4};
    auto options = behaviour("files");
    options.inputFiles = {{"in/data.bin", bytes}};
    options.outputPaths = {"out/copy.bin", "missing"};

    auto job = RecordedJob {compileWasmJobProgram(), std::move(options)};
    const auto& result = job.wait();
    check(job.errors == "error text");
    check(result.outputFiles.size() == 1);
    check(result.outputFiles[0].path == "out/copy.bin");
    check(result.outputFiles[0].contents
          == bytes + std::string {"\0\0", 2} + "end+");
};

auto tTrap = test("WasmJob/aTrapIsACrash") = []
{
    auto job = RecordedJob {compileWasmJobProgram(), behaviour("trap")};
    const auto& result = job.wait();
    check(result.status == WasmJobStatus::crashed);
    check(result.crashMessage == "unreachable");
    check(!result.stackOverflowed);
};

auto tStackOverflow = test("WasmJob/endlessRecursionOverflowsTheStack") = []
{
    auto job = RecordedJob {compileWasmJobProgram(), behaviour("recurse")};
    const auto& result = job.wait();
    check(result.status == WasmJobStatus::crashed);
    check(result.stackOverflowed);
};

auto tTerminate = test("WasmJob/terminateEndsAnEndlessLoop") = []
{
    auto job = RecordedJob {compileWasmJobProgram(), behaviour("loop")};
    check(job.waitForOutput("started\n"));
    check(job.job->isRunning());

    job.job->terminate();
    job.job->terminate();
    check(!job.job->isRunning());
    check(job.timesFinished == 0);

    check(job.wait().status == WasmJobStatus::terminated);
    waitForStrayCallbacks();
    check(job.timesFinished == 1);
};

auto tDestroyed = test("WasmJob/aDestroyedJobReportsNothing") = []
{
    auto running = RecordedJob {compileWasmJobProgram(), behaviour("loop")};
    check(running.waitForOutput("started\n"));
    running.job.reset();

    auto starting = RecordedJob {compileWasmJobProgram(), behaviour("split")};
    starting.job.reset();

    auto terminated = RecordedJob {compileWasmJobProgram(), behaviour("loop")};
    terminated.job->terminate();
    terminated.job.reset();

    waitForStrayCallbacks();
    check(running.timesFinished == 0);
    check(starting.timesFinished == 0);
    check(starting.output.empty());
    check(terminated.timesFinished == 0);
};

auto tDestroyedFromCallback = test("WasmJob/canBeDestroyedFromItsCallbacks") = []
{
    auto finished = false;
    auto options = behaviour("split");
    auto fromOutput = std::optional<WasmJob> {};
    options.onOutput = [&](std::string_view) { fromOutput.reset(); };
    options.onFinished = [&](const WasmJobResult&) { finished = true; };
    fromOutput.emplace(compileWasmJobProgram(), options);
    check(Threads::runEventLoopUntil([&] { return !fromOutput; }, bound));
    waitForStrayCallbacks();
    check(!finished);

    auto code = 0;
    auto fromFinished = std::optional<WasmJob> {};
    options.onOutput = [](std::string_view) {};
    options.onFinished = [&](const WasmJobResult& result)
    {
        fromFinished.reset();
        code = result.exitCode;
    };
    fromFinished.emplace(compileWasmJobProgram(), options);
    check(Threads::runEventLoopUntil([&] { return !fromFinished; }, bound));
    check(code == 7);
};

auto tTwoAtOnce = test("WasmJob/twoJobsShareAModuleAtOnce") = []
{
    const auto program = compileWasmJobProgram();
    auto first = RecordedJob {program, behaviour("loop")};
    auto second = RecordedJob {program, behaviour("loop")};
    check(first.waitForOutput("started\n"));
    check(second.waitForOutput("started\n"));

    first.job->terminate();
    check(first.wait().status == WasmJobStatus::terminated);
    check(second.job->isRunning());

    auto third = RecordedJob {program, behaviour("split")};
    check(third.wait().exitCode == 7);
};

auto tModuleOutlived = test("WasmJob/aJobOutlivesItsModuleHandle") = []
{
    auto program = std::optional {compileWasmJobProgram()};
    auto job = RecordedJob {*program, behaviour("split")};
    program.reset();
    check(job.wait().exitCode == 7);
};

auto tInvalidModule = test("WasmJob/bytesThatAreNoModuleCrash") = []
{
    auto job = RecordedJob {WasmModule {Strings::asBytes("not a module")},
                            WasmJobOptions {}};
    const auto& result = job.wait();
    check(result.status == WasmJobStatus::crashed);
    check(!result.crashMessage.empty());
};

auto tNotWasi = test("WasmJob/aModuleWithNoStartCrashes") = []
{
    auto job = RecordedJob {WasmModule {moduleAnswering42}, WasmJobOptions {}};
    check(Strings::contains(job.wait().crashMessage, "_start"));
};

auto tCustomWorker = test("WasmJob/runsAWorkerScriptOfItsOwn") = []
{
    auto options = WasmJobOptions {};
    options.programName = "answer";
    options.inputFiles = {{"in", "contents"}};
    options.workerScript = R"js(
        serveWasmJob(async ({module, args, files, write}) => {
          const {exports} = await WebAssembly.instantiate(module, {});
          write('stdout', args.join(' '));
          return {exitCode: exports.answer(),
                  files: new Map([['out', files.get('in')]])};
        });
    )js";

    auto job = RecordedJob {WasmModule {moduleAnswering42}, std::move(options)};
    const auto& result = job.wait();
    check(result.exitCode == 42);
    check(job.output == "answer");
    check(result.outputFiles.size() == 1);
    check(result.outputFiles[0].contents == "contents");
};

auto tBrokenWorker = test("WasmJob/aWorkerScriptThatFailsIsACrash") = []
{
    auto options = WasmJobOptions {};
    options.workerScript = "throw new Error('broken on purpose');";

    auto job = RecordedJob {WasmModule {moduleAnswering42}, std::move(options)};
    const auto& result = job.wait();
    check(result.status == WasmJobStatus::crashed);
    check(Strings::contains(result.crashMessage, "broken on purpose"));
};
} // namespace WasmJobTests
