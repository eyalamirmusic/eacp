#include "AllocationWatch.h"
#include "BlockStatistics.h"
#include "CoreMLBackend.h"
#include "HistoryGraph.h"

#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Threads/ThreadPool.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/UI/UI.h>

#include <Gallery/Demo.h>
#include <Gallery/HeadlessCheck.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <new>
#include <utility>

namespace ComputeBackendsDemo
{
namespace
{
constexpr auto maximumCost = 64;
constexpr auto statsRefreshSeconds = 0.25;
constexpr auto checkedMsPerBackend = 3000;
constexpr auto margin = 20.f;
constexpr auto titleHeight = 30.f;
constexpr auto rowHeight = 26.f;
constexpr auto rowGap = 4.f;
constexpr auto sectionGap = 10.f;

struct IntervalPreset
{
    std::string name;

    // Zero for a fixed period.
    double sampleRate = 0.0;
    double fixedMs = 0.0;

    Time::Nanoseconds periodFor(int elements) const
    {
        auto seconds =
            sampleRate > 0.0 ? (double) elements / sampleRate : fixedMs / 1000.0;
        return {std::llround(seconds * 1e9)};
    }
};

const Vector<int> elementPresets {64, 128, 256, 512, 1024, 2048, 4096};
constexpr auto defaultElementPreset = 3;

const Vector<IntervalPreset>& intervalPresets()
{
    static const auto presets =
        Vector<IntervalPreset> {{.name = "Audio at 44.1 kHz", .sampleRate = 44100.0},
                                {.name = "Audio at 48 kHz", .sampleRate = 48000.0},
                                {.name = "Audio at 96 kHz", .sampleRate = 96000.0},
                                {.name = "Every 2 ms", .fixedMs = 2.0},
                                {.name = "Every 5 ms", .fixedMs = 5.0},
                                {.name = "Every 20 ms", .fixedMs = 20.0}};
    return presets;
}

constexpr auto defaultIntervalPreset = 1;

BlockFormat makeFormat(int elementPreset, int intervalPreset)
{
    auto elements = elementPresets[elementPreset];
    return {.elements = elements,
            .period = intervalPresets()[intervalPreset].periodFor(elements)};
}

std::string describeCallback(const SessionReport& report)
{
    return Strings::format("Callback: every {:.3f} ms on a {} thread",
                           report.period.milliseconds(),
                           report.isCallbackRealtime ? "realtime" : "high-priority");
}

std::string describeReady(const BlockStatistics& statistics)
{
    auto text = describeTimes(statistics.readyTimes());

    if (statistics.unseenResults() > 0)
        text += Strings::format(", {} of {} not before the next callback",
                                statistics.unseenResults(),
                                statistics.blocks());

    return text;
}

std::string describeMisses(const BlockStatistics& statistics)
{
    return Strings::format("{} deadlines, {} worker blocks",
                           statistics.missedDeadlines(),
                           statistics.missedBlocks());
}

std::string describeLatency(const SessionReport& report)
{
    return Strings::format("{} blocks, {:.2f} ms",
                           report.latencyBlocks,
                           report.latencyBlocks * report.period.milliseconds());
}

std::string describeAgreement(const Agreement& agreement)
{
    return Strings::format("{} match the interpreter: {}",
                           agreement.allAgree() ? "All" : "NOT all",
                           agreement.describe());
}

struct NamedChoice
{
    BackendChoice choice;
    std::string name;
};

// Core ML once per compute-unit setting.
Vector<NamedChoice> allBackendChoices()
{
    auto choices = Vector<NamedChoice> {};

    for (const auto& backend: allBackends())
    {
        if (backend.kind != BackendKind::CoreML)
        {
            choices.add({{.kind = backend.kind}, backend.name});
            continue;
        }

        for (const auto& units: allCoreMLUnits())
            choices.add({{.kind = backend.kind, .units = units.kind},
                         backend.name + " on " + units.name});
    }

    return choices;
}

bool isMissingOnPurpose(const BackendChoice& choice, KernelKind kernel)
{
    return choice.kind == BackendKind::CoreML && !hasCoreMLVersion(kernel);
}

bool hasComparedCoreML(const Agreement& agreement)
{
    for (const auto& result: agreement.backends)
        if (result.backend == BackendKind::CoreML)
            return result.isAvailable;

    return false;
}

// Every block size at every interval, the kernel and backend changing with each.
// Whether each switch was followed by callbacks of its own.
bool switchThroughEveryFormat(CallbackEngine& engine)
{
    auto switches = 0;
    auto failures = 0;

    for (auto interval = 0; interval < intervalPresets().size(); ++interval)
        for (auto elements = 0; elements < elementPresets.size(); ++elements)
        {
            auto selection = Selection {
                .kernel = allKernels()[switches % allKernels().size()].kind,
                .backend = {allBackends()[elements % allBackends().size()].kind},
                .format = makeFormat(elements, interval)};

            auto report = engine.apply(selection);
            auto isAnswered = [&]
            {
                auto hasRecord = false;
                engine.readRecords(
                    [&](const BlockRecord& record)
                    { hasRecord |= record.session == report.session; });
                return hasRecord;
            };

            auto hasSwitched =
                !report.isRunning
                || Time::waitUntil(isAnswered, Time::MS {2'000}, Time::MS {1});

            if (!hasSwitched || !report.agreement.allAgree())
                ++failures;

            ++switches;
        }

    Console::print(Strings::format(
        "{} switches of block size and interval, {} failed", switches, failures));
    return failures == 0;
}

// The saturation kernel at the ends of its cost and of the block sizes, on every
// compute-unit setting. Whether every backend agreed.
bool compareCoreMLAtTheExtremes()
{
    if (!hasCoreML())
        return true;

    auto largest = 0.0;
    auto allAgree = true;

    for (const auto& units: allCoreMLUnits())
        for (auto cost: {1, maximumCost})
            for (auto elementPreset: {0, elementPresets.size() - 1})
            {
                auto format = makeFormat(elementPreset, defaultIntervalPreset);
                auto agreement =
                    checkAgreement(KernelKind::Saturation,
                                   units.kind,
                                   format,
                                   {.elementCount = (std::uint32_t) format.elements,
                                    .cost = (std::uint32_t) cost});

                allAgree =
                    allAgree && agreement.allAgree() && hasComparedCoreML(agreement);

                for (const auto& result: agreement.backends)
                    if (result.backend == BackendKind::CoreML)
                        largest = std::max(largest, result.maxDifference);
            }

    Console::print(Strings::format(
        "Core ML at 1 and {} stages, {} and {} elements: at most {:.1e} of {:.0e}",
        maximumCost,
        elementPresets.front(),
        elementPresets.back(),
        largest,
        agreementTolerance(BackendKind::CoreML)));
    return allAgree;
}

// Whether results came back once the cost of a running session changed.
bool changeCostWhileRunning(CallbackEngine& engine)
{
    if (!hasCoreML())
        return true;

    constexpr auto newCost = 11u;
    auto selection = Selection {
        .kernel = KernelKind::Saturation,
        .backend = {BackendKind::CoreML},
        .format = makeFormat(defaultElementPreset, defaultIntervalPreset)};
    engine.setCost(selection.cost);
    auto report = engine.apply(selection);

    if (!report.isRunning)
        return false;

    engine.setCost(newCost);

    auto changed = BlockStatistics {};
    auto hasNewResults = [&]
    {
        engine.readRecords(
            [&](const BlockRecord& record)
            {
                if (record.session == report.session && record.cost == newCost)
                    changed.add(record);
            });
        return !changed.readyTimes().isEmpty();
    };

    auto hasRebuilt = Time::waitUntil(hasNewResults, Time::MS {10'000});
    Console::print(Strings::format(
        "Cost changed under Core ML: {} blocks missed while the model was rebuilt, "
        "{} deadlines, callback {}",
        changed.missedBlocks(),
        changed.missedDeadlines(),
        describeTimes(changed.callbackTimes())));
    return hasRebuilt;
}

bool seesAnAllocation()
{
    constexpr auto allocationAndFree = 2u;
    auto heapCalls = std::atomic<std::uint64_t> {0};

    {
        auto watch = AllocationWatch {heapCalls};
        ::operator delete(::operator new(64));
    }

    return heapCalls.load() == allocationAndFree;
}

// Prints what the callback thread allocated and freed since it was made or last
// asked, and remembers whether it ever did.
class HeapCallReport
{
public:
    explicit HeapCallReport(const CallbackEngine& engineToUse)
        : engine(engineToUse)
    {
    }

    void print(const std::string& label)
    {
        if (!AllocationWatch::isSupported())
            return;

        auto total = engine.callbackHeapCalls();
        Console::print(label
                       + Strings::format("{} allocations and frees on the callback "
                                         "thread",
                                         total - std::exchange(printed, total)));
    }

    // Whether the check could tell and found none, or could not tell at all.
    bool conclude() const
    {
        if (!AllocationWatch::isSupported())
        {
            Console::print("Allocations: not checked, this build's heap does not "
                           "report them");
            return true;
        }

        auto isWatching = seesAnAllocation();
        Console::print(
            Strings::format("Allocations: {} on the callback thread in all, the "
                            "watch {}",
                            engine.callbackHeapCalls(),
                            isWatching ? "seeing one made on purpose"
                                       : "NOT seeing one made on purpose"));
        return isWatching && engine.callbackHeapCalls() == 0;
    }

private:
    const CallbackEngine& engine;
    std::uint64_t printed = 0;
};

int measureEveryBackend()
{
    if (!Platform::hasThreads())
    {
        Console::print("ComputeBackends: this platform has no threads");
        return 0;
    }

    auto engine = CallbackEngine {{.watchesAllocations = true}};
    auto heapCalls = HeapCallReport {engine};
    auto exitCode = switchThroughEveryFormat(engine) ? 0 : 1;
    heapCalls.print("Those switches: ");

    if (!compareCoreMLAtTheExtremes())
        exitCode = 1;

    if (!changeCostWhileRunning(engine))
        exitCode = 1;

    if (hasCoreML())
        heapCalls.print("That cost change: ");

    for (const auto& kernel: allKernels())
        for (const auto& backend: allBackendChoices())
        {
            auto selection = Selection {
                .kernel = kernel.kind,
                .backend = backend.choice,
                .format = makeFormat(defaultElementPreset, defaultIntervalPreset)};
            engine.setCost(selection.cost);

            auto report = engine.apply(selection);
            Console::print(Strings::format("{} / {}", kernel.name, backend.name));
            Console::print("  path       " + report.path);
            Console::print("  agreement  " + describeAgreement(report.agreement));

            if (!report.agreement.allAgree())
                exitCode = 1;

            if (backend.choice.kind == BackendKind::CoreML)
            {
                auto isExpected = !isMissingOnPurpose(backend.choice, kernel.kind);

                if (isExpected != report.isRunning
                    || isExpected != hasComparedCoreML(report.agreement))
                    exitCode = 1;
            }

            if (!report.isRunning)
                continue;

            Console::print("  planned    " + report.plan);

            auto statistics = BlockStatistics {};
            Time::sleepMS(checkedMsPerBackend);
            engine.readRecords(
                [&](const BlockRecord& record)
                {
                    if (record.session == report.session)
                        statistics.add(record);
                });

            Console::print("  thread     " + describeCallback(report));
            Console::print("  woke late  "
                           + describeTimes(statistics.wakeLatenesses()));
            Console::print("  callback   "
                           + describeTimes(statistics.callbackTimes()));
            Console::print("  ready      " + describeReady(statistics));
            Console::print("  missed     " + describeMisses(statistics)
                           + Strings::format(", in {} blocks", statistics.blocks()));
            Console::print("  latency    " + describeLatency(report));
            heapCalls.print("  heap       ");

            if (statistics.blocks() == 0)
                exitCode = 1;
        }

    return heapCalls.conclude() ? exitCode : 1;
}

enum class RowShown
{
    Always,
    WithCoreML
};

struct CaptionedRow
{
    CaptionedRow(const std::string& name,
                 UI::Component& contentToShow,
                 RowShown shown = RowShown::Always)
        : caption(name)
        , content(contentToShow)
        , isShown(shown == RowShown::Always || hasCoreML())
    {
    }

    UI::Label caption;
    UI::Component& content;
    bool isShown;
};

struct DemoRoot final : UI::Component
{
    DemoRoot()
    {
        title.setFontSize(20.f);

        for (const auto& kernel: allKernels())
            kernelBox.addItem(kernel.name);

        for (const auto& backend: allBackends())
            backendBox.addItem(backend.name);

        for (const auto& units: allCoreMLUnits())
            unitsBox.addItem(units.name);

        for (auto elements: elementPresets)
            elementsBox.addItem(Strings::format("{} elements", elements));

        for (const auto& preset: intervalPresets())
            intervalBox.addItem(preset.name);

        kernelBox.setSelectedIndex(1);
        backendBox.setSelectedIndex(1);
        unitsBox.setSelectedIndex(0);
        elementsBox.setSelectedIndex(defaultElementPreset);
        intervalBox.setSelectedIndex(defaultIntervalPreset);

        for (auto* box:
             {&kernelBox, &backendBox, &unitsBox, &elementsBox, &intervalBox})
            box->onChange = [this](int) { applySelection(); };

        costSlider.setValue((float) (Selection {}.cost - 1) / (maximumCost - 1));
        costSlider.onValueChange = [this](float) { costChanged(); };
        costSlider.onDragEnd = [this] { applySelection(); };

        for (auto& row: rows)
        {
            row.caption.setThemeColour(UI::ThemeKeys::dimText);
            row.caption.setVisible(row.isShown);
            row.content.setVisible(row.isShown);
            addChildren({row.caption, row.content});
        }

        addChildren({title, history});
        costChanged();
        applySelection();
    }

    void resized() override
    {
        auto area = getLocalBounds().inset(margin);
        title.setBounds(area.removeFromTop(titleHeight));
        area.removeFromTop(sectionGap);

        for (auto& row: rows)
        {
            if (!row.isShown)
                continue;

            auto line = area.removeFromTop(rowHeight);
            row.caption.setBounds(line.removeFromLeft(150.f));
            auto isLabel = dynamic_cast<UI::Label*>(&row.content) != nullptr;
            row.content.setBounds(isLabel ? line : line.withWidth(260.f));
            area.removeFromTop(rowGap);
        }

        area.removeFromTop(sectionGap);
        history.setBounds(area);
    }

    Selection selection() const
    {
        return {
            .kernel = allKernels()[kernelBox.getSelectedIndex()].kind,
            .backend = {.kind = allBackends()[backendBox.getSelectedIndex()].kind,
                        .units = allCoreMLUnits()[unitsBox.getSelectedIndex()].kind},
            .format = makeFormat(elementsBox.getSelectedIndex(),
                                 intervalBox.getSelectedIndex()),
            .cost = cost()};
    }

    std::uint32_t cost() const
    {
        return 1u
               + (std::uint32_t) std::lround(costSlider.getValue()
                                             * (maximumCost - 1));
    }

    void costChanged()
    {
        engine.setCost(cost());
        costValue.setText(describeCost(selection().kernel, cost()));
    }

    // Prepared on the pool's one thread, the latest selection winning.
    void applySelection()
    {
        costChanged();

        if (!Platform::hasThreads())
        {
            path.setText("This platform has no threads to run a callback on");
            return;
        }

        if (isPreparing)
        {
            isSelectionStale = true;
            return;
        }

        isPreparing = true;
        path.setText("Preparing...");

        auto prepared = std::make_shared<SessionReport>();
        pool.submit(Threads::PoolTask {.work = [this, prepared, wanted = selection()]
                                       { *prepared = engine.apply(wanted); },
                                       .onMainThread = [this, prepared]
                                       { selectionApplied(*prepared); }});
    }

    void selectionApplied(const SessionReport& newReport)
    {
        isPreparing = false;
        report = newReport;
        path.setText(report.path);
        plan.setText(report.plan);
        thread.setText(report.isRunning ? describeCallback(report)
                                        : "Callback: stopped");
        latency.setText(describeLatency(report));
        agreement.setText(describeAgreement(report.agreement));

        if (std::exchange(isSelectionStale, false))
            applySelection();
    }

    void tick(double seconds)
    {
        engine.readRecords(
            [this](const BlockRecord& record)
            {
                statistics.add(record);
                history.add(record);
            });
        sinceRefresh += seconds;

        if (sinceRefresh < statsRefreshSeconds)
            return;

        sinceRefresh = 0.0;
        showStatistics();
    }

    void showStatistics()
    {
        auto isCurrent = report.isRunning && statistics.session() == report.session;

        lateness.setText(isCurrent ? describeTimes(statistics.wakeLatenesses())
                                   : "-");
        callback.setText(isCurrent ? describeTimes(statistics.callbackTimes())
                                   : "-");
        ready.setText(isCurrent ? describeReady(statistics) : "-");
        missed.setText(isCurrent ? describeMisses(statistics) : "-");
    }

    CallbackEngine engine;
    BlockStatistics statistics;
    SessionReport report;
    double sinceRefresh = 0.0;
    bool isPreparing = false;
    bool isSelectionStale = false;

    UI::Label title {"One set of kernels, every backend, one realtime callback"};
    UI::ComboBox kernelBox;
    UI::ComboBox backendBox;
    UI::ComboBox unitsBox;
    UI::ComboBox elementsBox;
    UI::ComboBox intervalBox;
    UI::Slider costSlider;
    UI::Label costValue;
    UI::Label path;
    UI::Label plan;
    UI::Label thread;
    UI::Label lateness;
    UI::Label callback;
    UI::Label ready;
    UI::Label missed;
    UI::Label latency;
    UI::Label agreement;
    HistoryGraph history;

    std::array<CaptionedRow, 16> rows {
        {{"Kernel", kernelBox},
         {"Backend", backendBox},
         {"Core ML units", unitsBox, RowShown::WithCoreML},
         {"Block", elementsBox},
         {"Interval", intervalBox},
         {"Cost", costSlider},
         {"Work per element", costValue},
         {"Path in use", path},
         {"Planned, unmeasured", plan, RowShown::WithCoreML},
         {"Thread", thread},
         {"Callback woke late by", lateness},
         {"In the callback", callback},
         {"Result ready after", ready},
         {"Missed", missed},
         {"Added latency", latency},
         {"Agreement", agreement}}};

    // Last, so it is joined before anything its task or callback names.
    Threads::ThreadPool pool {{.threadCount = 1}};
};

struct DemoHost final : UI::HostFor<DemoRoot>
{
    DemoHost()
        : HostFor({.fontPointSize = 13.f})
    {
        setContinuous(true);
    }

    void update(Threads::FrameTime frame) override { root.tick(frame.delta); }
};

Graphics::WindowOptions makeOptions()
{
    return {.title = "eacp GPU — compute backends",
            .width = 960,
            .height = 830,
            .minWidth = 700,
            .minHeight = 730};
}
} // namespace
} // namespace ComputeBackendsDemo

EACP_DEMO(ComputeBackends)
{
    return Gallery::runOrCheck(
        argc,
        argv,
        "ComputeBackends",
        "One set of compute kernels under a realtime callback, on the GPU, the "
        "CPU and Core ML. --check measures every kernel on every backend and "
        "prints it.",
        measureEveryBackend,
        [] { return Graphics::runWindowedApp<DemoHost>(makeOptions()); });
}
