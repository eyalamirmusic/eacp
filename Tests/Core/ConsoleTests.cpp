#include "Common.h"

#include <eacp/Core/App/Args.h>

using namespace nano;

namespace ConsoleTests
{
namespace Proc = eacp::Processes;

Proc::ProcessResult runHarness(const eacp::Vector<std::string>& args)
{
    return Proc::run(EACP_CONSOLE_HARNESS, args);
}

Proc::ProcessResult runHarnessWith(const eacp::Vector<std::string>& args,
                                   const std::string& name,
                                   const std::string& value)
{
    auto options = Proc::ProcessOptions {};
    options.executable = EACP_CONSOLE_HARNESS;
    options.arguments = args;
    options.environment.add({name, value});
    return Proc::run(std::move(options));
}

Proc::ProcessResult runHarnessOnStoredArgs(const eacp::Vector<std::string>& args)
{
    return runHarnessWith(args, "EACP_CONSOLE_HARNESS_STORED", "1");
}

Proc::ProcessResult runHarnessNamed(const std::string& argv0,
                                    const eacp::Vector<std::string>& args)
{
    return runHarnessWith(args, "EACP_CONSOLE_HARNESS_ARGV0", argv0);
}

// A Windows console program's text-mode streams write "\n" as "\r\n", which
// is correct there, so the captured text is compared with the '\r's removed.
std::string withLfEndings(std::string text)
{
    std::erase(text, '\r');
    return text;
}

auto tReturnsTheBodysCode =
    test("Console/runConsole returns what the body returns") = []
{
    auto result = runHarness({"--exit", "3"});

    check(result.launched);
    check(result.exited);
    check(result.exitCode == 3);
    check(result.output.empty());
    check(result.errorOutput.empty());
};

auto tPrintGoesToStdout = test("Console/print writes a line to stdout") = []
{
    auto result = runHarness({"--say", "hello"});

    check(result.exitCode == 0);
    check(withLfEndings(result.output) == "hello\n");
    check(result.errorOutput.empty());
};

auto tExceptionIsReported =
    test("Console/an exception prints the program and exits 1") = []
{
    auto result = runHarness({"--throw"});

    check(result.exitCode == 1);
    check(result.output.empty());
    check(withLfEndings(result.errorOutput) == "ConsoleHarness: boom\n");
};

auto tProgramNameDropsExe =
    test("Console/the program name is argv[0]'s file name less .exe") = []
{
    auto exe = runHarnessNamed("some/dir/Tool.EXE", {"--throw"});

    check(exe.exitCode == 1);
    check(withLfEndings(exe.errorOutput) == "Tool: boom\n");

    auto dotted = runHarnessNamed("some/dir/tool.v2", {"--throw"});

    check(dotted.exitCode == 1);
    check(withLfEndings(dotted.errorOutput) == "tool.v2: boom\n");
};

auto tBadArgumentsExit2 =
    test("Console/bad arguments print the error and exit 2") = []
{
    auto result = runHarness({"--exit", "abc"});

    check(result.exitCode == eacp::Args::badArguments);
    check(result.output.empty());
    check(withLfEndings(result.errorOutput)
          == "ConsoleHarness: --exit needs a whole number, not 'abc'\n");
};

auto tHelpExits0 = test("Console/help prints to stdout and exits 0") = []
{
    auto result = runHarness({"--help"});
    auto output = withLfEndings(result.output);

    check(result.exitCode == 0);
    check(output.starts_with("Usage: ConsoleHarness [options]\n"));
    check(eacp::Strings::contains(output, "--say <value>"));
    check(result.errorOutput.empty());
};

auto tStoredArgs =
    test("Console/runConsole(body) runs on the stored command line") = []
{
    auto result = runHarnessOnStoredArgs({"--exit", "4", "--say", "stored"});

    check(result.exitCode == 4);
    check(withLfEndings(result.output) == "stored\n");
    check(result.errorOutput.empty());

    auto failed = runHarnessOnStoredArgs({"--throw"});

    check(failed.exitCode == 1);
    check(withLfEndings(failed.errorOutput) == "ConsoleHarness: boom\n");
};

const auto nonAsciiText = nonAsciiName();

auto tNonAsciiArgument =
    test("Console/a non-ASCII argument reaches the body as UTF-8") = []
{
    auto result = runHarness({"--say", nonAsciiText});

    check(result.exitCode == 0);
    check(withLfEndings(result.output) == nonAsciiText + "\n");

    auto stored = runHarnessOnStoredArgs({"--say", nonAsciiText});

    check(stored.exitCode == 0);
    check(withLfEndings(stored.output) == nonAsciiText + "\n");
};

// The command line the process started with must not replace an argument
// main() changed, here argv[0], even when the other arguments are not ASCII.
auto tReplacedArgumentIsKept = test(
    "Console/an argv[0] main() replaced is kept beside non-ASCII arguments") = []
{
    auto result =
        runHarnessNamed("some/dir/Tool.exe", {"--say", nonAsciiText, "--throw"});

    check(result.exitCode == 1);
    check(withLfEndings(result.errorOutput) == "Tool: boom\n");
};

auto tExplicitArgv = test(
    "Console/Parser::parse(argc, argv) reads a non-ASCII argument as UTF-8") = []
{
    auto result = runHarnessWith(
        {"--say", nonAsciiText}, "EACP_CONSOLE_HARNESS_EXPLICIT", "1");

    check(result.exitCode == 0);
    check(withLfEndings(result.output) == nonAsciiText + "\n");
};

// A list with fewer entries than the process's command line is not that command
// line, so nothing in it is recovered: the argument is stored exactly as main()
// got it, which the harness echoes to stderr first.
auto tShorterListIsStoredAsGiven =
    test("Console/a list shorter than the command line is stored as given") = []
{
    auto result = runHarnessWith(
        {"--say", nonAsciiText, "dropped"}, "EACP_CONSOLE_HARNESS_DROP_LAST", "1");

    check(result.exitCode == 0);
    check(!result.errorOutput.empty());
    check(withLfEndings(result.output) == withLfEndings(result.errorOutput));
};

auto tFailReportsLikeAParseError =
    test("Console/Parser::fail prints the error and exits 2") = []
{
    auto result = runHarness({"--fail", "nothing to validate"});

    check(result.exitCode == eacp::Args::badArguments);
    check(result.output.empty());
    check(withLfEndings(result.errorOutput)
          == "ConsoleHarness: nothing to validate\n");
};

Proc::ProcessResult runToolHarness(const std::string& toolCase,
                                   const eacp::Vector<std::string>& args = {})
{
    return runHarnessWith(args, "EACP_CONSOLE_HARNESS_TOOL", toolCase);
}

auto tToolReturnsTheBodysCode =
    test("Console/runTool returns what the body returns") = []
{
    auto result = runToolHarness("args", {"--exit", "3"});

    check(result.launched);
    check(result.exited);
    check(result.exitCode == 3);
    check(result.output.empty());
    check(result.errorOutput.empty());
};

auto tToolStoresTheCommandLine =
    test("Console/runTool stores the command line, or takes a stored one") = []
{
    for (const auto* entryPoint: {"args", "stored"})
    {
        auto result =
            runToolHarness(entryPoint, {"--exit", "4", "--say", nonAsciiText});

        check(result.exitCode == 4);
        check(withLfEndings(result.output) == nonAsciiText + "\n");
        check(result.errorOutput.empty());
    }
};

auto tToolExceptionIsReported =
    test("Console/runTool prints an exception and exits 1") = []
{
    auto result = runToolHarness("args", {"--throw"});

    check(result.exitCode == 1);
    check(result.output.empty());
    check(withLfEndings(result.errorOutput) == "ConsoleHarness: boom\n");
};

auto tToolHasNoLoop =
    test("Console/runTool runs the body on the main thread with no loop") = []
{
    auto result = runToolHarness("loop");

    check(result.exitCode == 0);
    check(withLfEndings(result.output) == "loop running: no\nmain thread: yes\n");
};

auto tToolShutsDown =
    test("Console/runTool runs shutdown callbacks and drops posted work") = []
{
    auto result = runToolHarness("leftovers");

    check(result.exitCode == 5);
    check(withLfEndings(result.output) == "body\nshutdown\n");
    check(result.errorOutput.empty());
};

auto tToolPumps = test("Console/a runTool body can pump posted work") = []
{
    auto result = runToolHarness("pump");

    check(result.exitCode == 6);
    check(withLfEndings(result.output) == "posted\ndelayed ran: yes\n");
    check(result.errorOutput.empty());
};

auto tToolQuit =
    test("Console/quit in a runTool body ends its pump, not the body") = []
{
    auto pumping = runToolHarness("quit-pumping");

    check(pumping.exitCode == 3);
    check(withLfEndings(pumping.output)
          == "pump stopped: yes\nquit value kept: yes\n");

    auto unpumped = runToolHarness("quit");

    check(unpumped.exitCode == 3);
    check(unpumped.output.empty());
    check(unpumped.errorOutput.empty());
};
} // namespace ConsoleTests
