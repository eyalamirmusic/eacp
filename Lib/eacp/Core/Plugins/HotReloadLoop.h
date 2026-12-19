#pragma once

#include "../Process/BuildRunner.h"
#include "../Utils/SourceWatcher.h"
#include "HotReloadTarget.h"
#include "ReloadableLibrary.h"

namespace eacp::Plugins
{
struct BuildFailure
{
    std::string output;
    bool launched = false;
    bool exited = false;
    int exitCode = -1;

    // The output line most likely to name the cause.
    std::string summary;
};

BuildFailure buildFailureFrom(const Processes::ProcessResult& result);

// Main thread only; every callback runs on the main thread and must not destroy
// the loop.
class HotReloadLoop
{
public:
    enum class State
    {
        Idle,
        Building,
        Loaded,
        BuildFailed,
        LoadFailed
    };

    struct Options
    {
        Files::SourceWatcher::Options sources;
        Processes::ProcessOptions buildCommand;
        FilePath modulePath;

        // Empty means the module's path with .pdb.
        FilePath symbolsPath;
        FilePath stagingDirectory = FilePath::appCacheDirectory() / "HotReload";
        std::string requiredSymbol;
        ReloadableLibrary::ValidateFunc validate = [](const DynamicLibrary&)
        { return std::string {}; };
    };

    explicit HotReloadLoop(const Options& options);
    HotReloadLoop(const HotReloadTarget& target, const std::string& requiredSymbol);

    HotReloadLoop(const HotReloadLoop&) = delete;
    HotReloadLoop& operator=(const HotReloadLoop&) = delete;
    HotReloadLoop(HotReloadLoop&&) = delete;
    HotReloadLoop& operator=(HotReloadLoop&&) = delete;

    void rebuild();

    [[nodiscard]] State getState() const;
    [[nodiscard]] std::string describeState() const;
    [[nodiscard]] int getGeneration() const;
    [[nodiscard]] ReloadableLibrary& getLibrary();
    [[nodiscard]] const FilePath& getSourceDirectory() const;
    [[nodiscard]] const Vector<FilePath>& getWatchedPaths() const;

    std::function<void()> onBuildStarted = [] {};
    std::function<void(std::string_view chunk)> onBuildOutput =
        [](std::string_view) {};
    std::function<void(ReloadableLibrary& library)> onReloaded =
        [](ReloadableLibrary&) {};
    std::function<void(const BuildFailure& failure)> onBuildFailed =
        [](const BuildFailure&) {};
    std::function<void(const std::string& error)> onLoadFailed =
        [](const std::string&) {};
    std::function<void()> onStateChanged = [] {};

private:
    Files::FileWatcher::ChangedFunc rebuildOnChange();
    void startBuilding();
    void buildFinished(const Processes::ProcessResult& result);
    void reload();
    void setState(State newState);

    ReloadableLibrary library;
    Processes::BuildRunner runner;
    State state = State::Idle;
    std::string failureMessage;
    Files::SourceWatcher watcher;
};

HotReloadLoop::Options hotReloadOptions(const HotReloadTarget& target);
} // namespace eacp::Plugins
