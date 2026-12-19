#pragma once

#include "../Utils/Common.h"
#include "AppEnvironment.h"
#include "Shutdown.h"

namespace eacp::Apps
{
struct AppBase
{
    virtual ~AppBase() = default;
};

template <typename T>
struct App : AppBase
{
    template <typename... Args>
    explicit App(Args&&... args)
        : app(std::forward<Args>(args)...)
    {
    }

    T app;
};

using AppHandle = OwningPointer<AppBase>;
using AppFactory = Callback;

AppHandle& getGlobalApp();
AppFactory& getAppFactory();

void destroyApp();

// What run<T>() returns; reset on each run(). Any thread.
void setReturnValue(int returnValue);
int getReturnValue();

void quit();
void quit(int returnValue);

// Any thread; returns at once and recreates the app on the next loop turn.
void restart();

// For a local file or folder use Files::openWithSystem.
void openExternalURL(const std::string& url);

// Call early, e.g. from the app struct's constructor. No-op off macOS.
void setDockIconVisible(bool visible);

// An empty string clears it. On Windows, a no-op until a top-level window
// exists. No-op on Linux and iOS.
void setAppBadge(const std::string& text);

// macOS only: the Dock icon clicked while no window is visible.
void setReopenHandler(const Callback& handler);
const Callback& getReopenHandler();

// iOS and Android only; called on the main thread.
void setSuspendHandler(std::function<void(bool suspended)> handler);

namespace Detail
{
void setSuspended(bool suspended);
} // namespace Detail

// macOS only. Return false to refuse a user's quit request; quit() and a
// system logout bypass it.
void setQuitHandler(std::function<bool()> handler);

// A replacement NSApplicationDelegate calls this from
// applicationShouldTerminate: and replies NSTerminateCancel.
void requestQuit();

// Always false off macOS.
bool isSystemPoweringOff();

namespace Detail
{
void observeSystemPowerOff();
} // namespace Detail

// False for local, ad-hoc and development-signed builds, and on Linux.
bool isDistributionSigned();

struct FilePickerOptions
{
    Vector<std::string> allowedExtensions;
    std::string title;
    std::string initialDirectory;
    bool allowMultiple = false;
};

// UI thread only; blocks. std::nullopt on cancel or where unsupported.
std::optional<std::string> chooseFile(const FilePickerOptions& options = {});

// UI thread only; blocks. Empty on cancel or where unsupported.
Vector<std::string> chooseFiles(const FilePickerOptions& options = {});

struct FileSaveOptions
{
    Vector<std::string> allowedExtensions;
    std::string suggestedName;
    std::string title;
    std::string initialDirectory;
};

// UI thread only; blocks. The path need not exist; overwrite is confirmed.
std::optional<std::string> chooseSaveFile(const FileSaveOptions& options = {});

// UI thread only; blocks.
std::optional<std::string> chooseDirectory();

using FileChosenCallback = std::function<void(const std::optional<std::string>&)>;
using FilesChosenCallback = std::function<void(const Vector<std::string>&)>;

// Call on the UI thread; return at once, and `onChosen` runs later on the UI
// thread, exactly once. On the web, call from inside a user gesture.
void chooseFileAsync(const FilePickerOptions& options, FileChosenCallback onChosen);
void chooseFilesAsync(const FilePickerOptions& options,
                      FilesChosenCallback onChosen);
void chooseSaveFileAsync(const FileSaveOptions& options,
                         FileChosenCallback onChosen);
void chooseDirectoryAsync(const FilePickerOptions& options,
                          FileChosenCallback onChosen);

enum class MediaKind
{
    images,
    videos,
    imagesAndVideos
};

struct MediaPickerOptions
{
    MediaKind kind = MediaKind::imagesAndVideos;
    bool allowMultiple = false;
};

// Call on the UI thread; `onChosen` runs on the UI thread, exactly once. On
// iOS the paths are temporary copies: move or copy them to keep them.
void chooseMediaAsync(const MediaPickerOptions& options,
                      FilesChosenCallback onChosen);

namespace Detail
{
void runChooserLater(std::function<std::optional<std::string>()> chooser,
                     FileChosenCallback onChosen);
void runFilesChooserLater(std::function<Vector<std::string>()> chooser,
                          FilesChosenCallback onChosen);

// Lower case.
Vector<std::string> imageFileExtensions();
Vector<std::string> videoFileExtensions();

FilePickerOptions mediaFileOptions(const MediaPickerOptions& options);
FilePickerOptions singleFileOptions(FilePickerOptions options);
std::optional<std::string> firstPath(const Vector<std::string>& paths);
} // namespace Detail

// True when run<T>() was called from inside a dynamic library.
bool isRunningAsPlugin();

namespace Detail
{
void runAsPlugin(const AppFactory& createFunc);

// `args` are copied and passed to T's constructor on every construction, so T
// takes them by value or const reference.
template <typename T, typename... Args>
AppFactory makeAppFactory(Args&&... args)
{
    return [... capturedArgs = std::forward<Args>(args)]
    { getGlobalApp().template create<App<T>>(capturedArgs...); };
}

int runAppFactory(const AppFactory& createFunc);
int finishRootLoop();
} // namespace Detail

template <typename T, typename... Args>
int run(Args&&... args)
{
    return Detail::runAppFactory(
        Detail::makeAppFactory<T>(std::forward<Args>(args)...));
}

template <typename T>
int run(int argc, char* argv[])
{
    setCommandLineArgs(argc, argv);
    return run<T>();
}

// Runs `func` once on the first loop turn, then quits.
int run(const Callback& func);

// A std::exception escaping `body` is printed to stderr and exits with 1.
int runConsole(int argc, char* argv[], const std::function<int()>& body);

// For a command line setCommandLineArgs() has already stored.
int runConsole(const std::function<int()>& body);

} // namespace eacp::Apps
