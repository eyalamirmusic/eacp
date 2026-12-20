#include "SelfTest.h"
#include "../ParentConsole.h"
#include "LauncherWindows.h"
#include "SiteApps.h"

#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Core/App/Args.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/FilePath.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/Strings.h>

#include <cstdio>

namespace eacp::Gallery
{
namespace
{
struct SelfTestOptions
{
    std::string snapshotDirectory;
    Vector<std::string> run;
    bool live = false;
};

// --run takes the demo and every argument after it, the demo's own options
// included, so only the arguments before it are the self-test's.
std::optional<int> readSelfTestOptions(SelfTestOptions& options)
{
    const auto& arguments = Apps::commandLineArgs();
    auto ownArguments = Vector<std::string> {};
    auto index = 2;

    for (; index < arguments.size() && arguments[index] != "--run"; ++index)
        ownArguments.add(arguments[index]);

    for (++index; index < arguments.size(); ++index)
        options.run.add(arguments[index]);

    auto cli = Args::Parser {
        "Gallery --self-test",
        "Checks the launcher headlessly: the demo list and a child's output."};
    cli.flag("--live",
             options.live,
             "also launch a console and a windowed demo from the launcher");
    cli.option("--snapshot",
               options.snapshotDirectory,
               "render the launcher and a console window into PNGs here")
        .hint("<dir>");
    cli.epilogue("--run <demo> [args...] runs a real console demo through the "
                 "capture and prints what it caught. It ends the self-test's "
                 "options: everything after the demo's name goes to the demo.");

    return cli.exitCodeFor(cli.parse(ownArguments));
}

class Checks
{
public:
    void expect(bool passed, std::string_view what)
    {
        if (passed)
        {
            Console::print(Strings::concat("ok    ", what));
            return;
        }

        ++failures;
        Console::printError(Strings::concat("FAIL  ", what));
    }

    int exitCode() const { return failures == 0 ? 0 : 1; }

private:
    int failures = 0;
};

int countRowsOf(const Vector<LauncherRow>& rows, const Demo& demo)
{
    return rows.countIf([&demo](const LauncherRow& row)
                        { return row.demo == &demo; });
}

bool everyDemoUnderItsHeading(const Vector<LauncherRow>& rows)
{
    auto heading = std::string_view {};
    auto sawHeading = false;

    for (auto& row: rows)
    {
        if (row.isHeading())
        {
            heading = row.module;
            sawHeading = true;
        }
        else if (!sawHeading || row.demo->module != heading || row.module != heading)
        {
            return false;
        }
    }

    return true;
}

bool noEmptyOrRepeatedHeading(const Vector<LauncherRow>& rows)
{
    auto seen = Vector<std::string_view> {};

    for (auto index = 0; index < rows.size(); ++index)
    {
        if (!rows[index].isHeading())
            continue;

        auto nextIsDemo = index + 1 < rows.size() && !rows[index + 1].isHeading();

        if (!nextIsDemo || !seen.addIfNotThere(rows[index].module))
            return false;
    }

    return true;
}

Vector<std::string_view> headingsOf(const Vector<LauncherRow>& rows)
{
    auto headings = Vector<std::string_view> {};

    for (auto& row: rows)
        if (row.isHeading())
            headings.add(row.module);

    return headings;
}

bool modulesInTableOrder(const Vector<LauncherRow>& rows, Span<const Demo> demos)
{
    auto expected = Vector<std::string_view> {};

    for (auto& demo: demos)
        expected.addIfNotThere(demo.module);

    return headingsOf(rows) == expected;
}

void checkGrouping(Span<const Demo> demos, Checks& checks)
{
    auto rows = groupByModule(demos);
    auto eachOnce = true;

    for (auto& demo: demos)
        eachOnce = eachOnce && countRowsOf(rows, demo) == 1;

    Console::print(Strings::concat(demos.size(), " demos"));
    checks.expect(eachOnce, "every demo is listed exactly once");
    checks.expect(everyDemoUnderItsHeading(rows),
                  "every demo is under its own module's heading");
    checks.expect(noEmptyOrRepeatedHeading(rows),
                  "each module has one heading, with demos under it");
    checks.expect(modulesInTableOrder(rows, demos),
                  "modules come in the order the table declares them");
}

constexpr auto sampleSiteJson = std::string_view {R"({"apps": [
  {"name": "GUI", "page": "Gallery/Gallery.html?arg=--demo&arg=GUI",
   "script": "Gallery.js", "description": "Widgets.", "module": "UI"},
  {"name": "HelloNetwork", "page": "HelloNetwork/HelloNetwork.html",
   "script": "HelloNetwork.js", "description": "", "module": "",
   "companion": "TestServer.mjs"},
  {"name": "Console", "page": "ConsoleGallery/ConsoleGallery.html?arg=--demo&arg=Console",
   "script": "ConsoleGallery.js", "description": "Prints.", "module": "Core",
   "console": true},
  {"name": "Canvas", "page": "Gallery/Gallery.html?arg=--demo&arg=Canvas",
   "script": "Gallery.js", "description": "Draws.", "module": "UI",
   "webgpu": true}
]})"};

void checkSiteApps(Checks& checks)
{
    auto site = readSiteApps(sampleSiteJson);
    checks.expect(site.size() == 4, "a site's apps.json lists each of its apps");

    if (site.size() != 4)
        return;

    auto demos = Vector<Demo> {};

    for (auto& app: site)
        demos.add(demoFor(app));

    auto rows = groupByModule(demos);
    auto expectedHeadings = Vector<std::string_view> {"UI", "Apps", "Core"};

    checks.expect(demos[1].module == standaloneModule,
                  "a site app of no module is listed under Apps");
    checks.expect(headingsOf(rows) == expectedHeadings && rows.size() == 7,
                  "site apps are grouped by module, in the order of apps.json");
    checks.expect(demos[2].kind == DemoKind::Console
                      && demos[0].kind == DemoKind::Window,
                  "a site app's kind follows its console flag");
    checks.expect(demos[1].description == "Needs TestServer.mjs."
                      && demos[3].description == "Draws. Needs WebGPU.",
                  "a site app's description says what it needs");
    checks.expect(pageFor(demos[0], site)
                      == "../Gallery/Gallery.html?arg=--demo&arg=GUI&gallery=1",
                  "a site demo opens its page with gallery=1 added");
    checks.expect(pageFor(demos[1], site)
                      == "../HelloNetwork/HelloNetwork.html?gallery=1",
                  "a site app opens its page with ?gallery=1");

    auto unlisted = Demo {.name = "Unlisted", .module = "UI"};
    checks.expect(pageFor(unlisted, site) == "?arg=--demo&arg=Unlisted&gallery=1",
                  "a demo the site does not list opens in this page");
}

bool onlyHeadings(const Vector<LauncherRow>& rows)
{
    return rows.countIf([](const LauncherRow& row) { return !row.isHeading(); })
           == 0;
}

int countHeadings(const Vector<LauncherRow>& rows)
{
    return rows.countIf([](const LauncherRow& row) { return row.isHeading(); });
}

bool listsExactly(const Vector<LauncherRow>& rows,
                  Span<const Demo> demos,
                  const std::function<bool(const Demo&)>& shouldShow)
{
    for (auto& demo: demos)
        if (countRowsOf(rows, demo) != (shouldShow(demo) ? 1 : 0))
            return false;

    return true;
}

bool sameRows(const Vector<LauncherRow>& a, const Vector<LauncherRow>& b)
{
    if (a.size() != b.size())
        return false;

    for (auto index = 0; index < a.size(); ++index)
        if (a[index].module != b[index].module || a[index].demo != b[index].demo)
            return false;

    return true;
}

void checkCollapsing(Span<const Demo> demos, Checks& checks)
{
    if (demos.empty())
        return;

    auto entries = LauncherList {demos};
    auto grouped = groupByModule(demos);
    auto module = demos[0].module;
    auto isInModule = [module](const Demo& demo) { return demo.module == module; };

    checks.expect(onlyHeadings(entries.getRows())
                      && entries.getRows().size() == countHeadings(grouped)
                      && !entries.isExpanded(module),
                  "every module starts collapsed, its heading alone shown");

    entries.toggle(module);
    auto heading = entries.findHeading(module);
    auto firstDemo = entries.findDemo(demos[0]);

    checks.expect(entries.isExpanded(module)
                      && listsExactly(entries.getRows(), demos, isInModule)
                      && heading >= 0 && firstDemo == heading + 1
                      && everyDemoUnderItsHeading(entries.getRows()),
                  "toggling a heading shows that module's demos under it alone");

    entries.toggle(module);

    checks.expect(onlyHeadings(entries.getRows()) && !entries.isExpanded(module),
                  "toggling it again collapses it");
}

void checkSearch(Span<const Demo> demos, Checks& checks)
{
    if (demos.empty())
        return;

    auto entries = LauncherList {demos};
    auto& last = demos[demos.size() - 1];
    entries.toggle(last.module);
    auto beforeSearch = entries.getRows();

    auto byName = Strings::toUpper(last.name);
    auto matchesName = [&byName](const Demo& demo)
    { return demoMatches(demo, byName); };
    entries.setQuery(byName);

    auto everyShownModuleExpanded = true;

    for (auto& row: entries.getRows())
        everyShownModuleExpanded =
            everyShownModuleExpanded && entries.isExpanded(row.module);

    checks.expect(entries.isSearching() && entries.findDemo(last) >= 0
                      && listsExactly(entries.getRows(), demos, matchesName)
                      && noEmptyOrRepeatedHeading(entries.getRows())
                      && everyDemoUnderItsHeading(entries.getRows())
                      && everyShownModuleExpanded,
                  "a search by name in another case shows the matches, expanded "
                  "under their modules, and hides modules without one");
    checks.expect(entries.getNumMatches() == demos.countIf(matchesName),
                  "the search counts its matches");

    auto module = demos[0].module;
    entries.setQuery(Strings::toLower(module));
    auto everyDemoOfModuleShown = true;

    for (auto& demo: demos)
        if (demo.module == module)
            everyDemoOfModuleShown =
                everyDemoOfModuleShown && entries.findDemo(demo) >= 0;

    checks.expect(everyDemoOfModuleShown && entries.findHeading(module) >= 0,
                  "a search by module name shows every demo of the module");

    auto* described =
        demos.findIf([](const Demo& demo) { return demo.description.size() > 4; });

    if (described != nullptr)
    {
        auto middle = described->description.size() / 2;
        auto part = Strings::toUpper(described->description.substr(middle - 2, 4));
        entries.setQuery(part);

        checks.expect(entries.findDemo(*described) >= 0,
                      "a search finds a demo by its description");
    }

    entries.setQuery("no demo is called this");

    checks.expect(entries.getRows().empty() && entries.getNumMatches() == 0,
                  "a search matching nothing shows no rows");

    entries.toggle(demos[0].module);
    entries.setQuery("");

    checks.expect(!entries.isSearching()
                      && sameRows(entries.getRows(), beforeSearch),
                  "clearing the search restores what was expanded before it");
}

void checkLauncherView(Span<const Demo> demos, Checks& checks)
{
    if (demos.empty())
        return;

    auto view = LauncherView {demos};
    auto* selected = view.getSelectedRow();

    checks.expect(onlyHeadings(view.getRows()) && selected != nullptr
                      && selected->isHeading()
                      && selected->module == demos[0].module,
                  "the launcher opens collapsed, its first module selected");

    view.toggleModule(demos[0].module);

    checks.expect(view.getList().findDemo(demos[0]) >= 0
                      && view.getSelectedRow() != nullptr
                      && view.getSelectedRow()->isHeading(),
                  "clicking a heading expands it and keeps it selected");

    auto& last = demos[demos.size() - 1];
    view.setQuery(last.name);

    checks.expect(view.getSelectedDemo() != nullptr
                      && view.getSummary().find(" of ") != std::string::npos,
                  Strings::concat("searching selects a match and says how many "
                                  "demos match: ",
                                  view.getSummary()));

    view.setQuery("");
    view.toggleModule(demos[0].module);

    auto* launched = static_cast<const Demo*>(nullptr);
    view.onLaunch = [&launched](const Demo& demo) { launched = &demo; };

    view.selectDemo(last.name);
    view.launchSelected();

    checks.expect(view.getList().isExpanded(last.module),
                  "selecting a demo expands its module");
    checks.expect(launched == &last, "Launch starts the selected demo");
}

struct ChildRun
{
    bool launched = false;
    bool finished = false;
    int exitCode = -1;
};

ChildRun runIntoConsole(
    ConsoleView& view,
    Vector<std::string> arguments,
    Time::MS timeout,
    const std::function<void(DemoProcess&)>& whileRunning = [](DemoProcess&) {})
{
    auto process = DemoProcess {consoleLaunch(view, std::move(arguments))};

    if (!process.launched())
        return {};

    auto finished = Threads::runEventLoopUntil(
        [&]
        {
            process.poll();

            if (process.isRunning())
                whileRunning(process);

            return !process.isRunning();
        },
        timeout);

    return {true, finished, process.getExitCode()};
}

bool containsLine(const Vector<std::string>& lines, std::string_view text)
{
    return lines.findIf([text](const std::string& line)
                        { return line.find(text) != std::string::npos; })
           != nullptr;
}

void checkEcho(Checks& checks)
{
    auto view = ConsoleView {"echo"};
    auto run = runIntoConsole(view, {"--self-test-child", "echo"}, Time::MS {30000});
    auto expected = Vector<std::string> {"out 1", "err 1", "partial"};

    checks.expect(run.launched, "a console child launches");
    checks.expect(run.finished && run.exitCode == 3,
                  "its exit code is reported once it exits");
    checks.expect(view.getLines() == expected,
                  "its stdout and stderr are captured in order, line by line");
    checks.expect(view.getStatus() == "exited with code 3",
                  "the console view says how it exited");
}

void checkList(Span<const Demo> demos, Checks& checks)
{
    auto view = ConsoleView {"list"};
    auto run = runIntoConsole(view, {"--list"}, Time::MS {30000});
    auto lines = view.getLines();
    auto allNamed = true;

    for (auto& demo: demos)
        allNamed = allNamed && containsLine(lines, demo.name);

    checks.expect(run.finished && run.exitCode == 0, "--list in a child exits 0");
    checks.expect(allNamed, "--list in a child names every demo");
}

void checkStop(Checks& checks)
{
    auto view = ConsoleView {"wait"};
    auto stopped = false;
    auto run =
        runIntoConsole(view,
                       {"--self-test-child", "wait"},
                       Time::MS {15000},
                       [&](DemoProcess& process)
                       {
                           if (!stopped && containsLine(view.getLines(), "waiting"))
                           {
                               process.stop();
                               stopped = true;
                           }
                       });

    checks.expect(stopped && run.finished, "Stop ends a running console demo");
    checks.expect(view.getStatus().starts_with("exited with code"),
                  "the console view reports the stopped demo's exit");
}

void runRealDemo(const Vector<std::string>& run, Checks& checks)
{
    auto arguments = Vector<std::string> {"--demo"};
    arguments.addFrom(run);

    auto view = ConsoleView {run[0]};
    auto result = runIntoConsole(view, arguments, Time::MS {180000});

    for (auto& line: view.getLines())
        Console::print(Strings::concat("    | ", line));

    Console::print(Strings::concat(run[0], ": ", view.getStatus()));
    checks.expect(result.finished, Strings::concat(run[0], " ran to its exit"));
}

const Demo* firstOfKind(Span<const Demo> demos, DemoKind kind)
{
    return demos.findIf([kind](const Demo& demo) { return demo.kind == kind; });
}

// The launcher in its window, launching the first console demo and the first
// windowed one as a click on Launch would, then closed with both still open.
void checkLiveLauncher(Span<const Demo> demos, Checks& checks)
{
    auto* console = firstOfKind(demos, DemoKind::Console);
    auto* windowed = firstOfKind(demos, DemoKind::Window);

    if (console == nullptr || windowed == nullptr)
        return;

    auto app = LauncherApp {demos};
    auto& view = app.getView();

    view.selectDemo(console->name);
    view.launchSelected();

    checks.expect(app.getConsoles().size() == 1,
                  "launching a console demo opens a console window");

    auto exited = Threads::runEventLoopUntil(
        [&] { return !app.getConsoles()[0]->isRunning(); }, Time::MS {180000});

    auto& output = app.getConsoles()[0]->getView();

    for (auto& line: output.getLines())
        Console::print(Strings::concat("    | ", line));

    checks.expect(
        exited && output.getStatus().starts_with("exited with code"),
        Strings::concat(
            console->name, " ran in its console window: ", output.getStatus()));

    view.selectDemo(windowed->name);
    view.launchSelected();
    Threads::runEventLoopFor(Time::MS {3000});

    checks.expect(
        view.getStatus().find("1 running") != std::string::npos,
        Strings::concat(
            windowed->name, " runs in a window of its own: ", view.getStatus()));
}

bool saveSnapshot(UI::ComponentHost& host,
                  float width,
                  float height,
                  const FilePath& path)
{
    host.setBounds({0.f, 0.f, width, height});
    host.resized();
    host.renderToImage(2.f);

    auto image = host.renderToImage(2.f);

    if (!image.isValid())
        return false;

    image.save(path);
    Console::print(Strings::concat("wrote ", path.str()));
    return true;
}

// The console window shows the demo --run named, if any.
void saveSnapshots(Span<const Demo> demos,
                   const FilePath& directory,
                   const Vector<std::string>& run,
                   Checks& checks)
{
    Files::createDirectories(directory);

    auto launcher = LauncherHost {demos};
    auto arguments = Vector<std::string> {"--self-test-child", "echo"};
    auto title = std::string {"echo"};

    if (!run.empty())
    {
        arguments = {"--demo"};
        arguments.addFrom(run);
        title = run[0];
    }

    auto console = ConsoleHost {title};
    runIntoConsole(console.view, arguments, Time::MS {180000});

    checks.expect(saveSnapshot(launcher, 860.f, 540.f, directory / "launcher.png"),
                  "the launcher renders");
    checks.expect(saveSnapshot(console, 760.f, 480.f, directory / "console.png"),
                  "a console window renders");
}
} // namespace

int runSelfTest(Span<const Demo> demos)
{
    auto options = SelfTestOptions {};

    if (auto code = readSelfTestOptions(options))
        return *code;

    auto checks = Checks {};

    checkGrouping(demos, checks);
    checkCollapsing(demos, checks);
    checkSearch(demos, checks);
    checkSiteApps(checks);
    checkLauncherView(demos, checks);
    checkEcho(checks);
    checkList(demos, checks);
    checkStop(checks);

    if (!options.run.empty())
        runRealDemo(options.run, checks);

    if (options.live)
        checkLiveLauncher(demos, checks);

    if (!options.snapshotDirectory.empty())
        saveSnapshots(
            demos, FilePath {options.snapshotDirectory}, options.run, checks);

    return checks.exitCode();
}

int runSelfTestChild(int argc, char** argv)
{
    useParentConsole();

    auto mode = argc > 2 ? std::string_view {argv[2]} : std::string_view {};

    if (mode == "echo")
    {
        Console::print("out 1");
        Time::sleepMS(50);
        Console::printError("err 1");
        Time::sleepMS(50);
        std::fputs("partial", stdout);
        std::fflush(stdout);
        return 3;
    }

    if (mode == "wait")
    {
        Console::print("waiting");
        Time::sleepMS(120000);
        return 0;
    }

    return 2;
}
} // namespace eacp::Gallery
