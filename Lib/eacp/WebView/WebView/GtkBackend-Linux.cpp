#include "WebViewBackend-Linux.h"

#include "Engine/RemoteEngine-Linux.h"

#include <eacp/Core/Plugins/ModuleInfo.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Singleton.h>
#include <eacp/Core/Utils/UniqueFd.h>
#include <eacp/Graphics/View/View-Linux.h>
#include <eacp/Graphics/Window/LinuxWindowSurface-Linux.h>
#include <eacp/Graphics/Window/LinuxWindowSystem-Linux.h>
#include <eacp/Graphics/Window/NativeChildSurface.h>

#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstring>
#include <memory>
#include <spawn.h>
#include <string>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#include <unordered_set>
#include <utility>
#include <vector>

extern char** environ;

// The WebKitGTK backend: WebKitGTK 4.1 runs in eacp-webkit-helper, a process
// of its own, so no GTK enters this one. The engine is a RemoteEngine over a
// socketpair to it, and the surface a NativeChildSurface whose X11 container
// the helper makes its GtkPlug inside (XEmbed). A WebView in no X11 window -
// headless, Wayland, or not yet in a window - keeps its page in the helper's
// off-screen window: everything but the pixels on screen still works.
namespace eacp::Graphics::detail
{
namespace
{
constexpr auto helperName = "eacp-webkit-helper";
constexpr auto helperOverrideVariable = "EACP_WEBKIT_HELPER";
constexpr auto helperDescriptor = 3;
constexpr auto embedPollInterval = Time::MS {250};
constexpr auto reapPollInterval = Time::MS {50};
constexpr auto reapTerminateAfter = 10;
constexpr auto reapKillAfter = 60;
constexpr auto helperGoneError = "the WebKit helper process exited";

bool isExecutableFile(const std::string& path)
{
    return !path.empty() && ::access(path.c_str(), X_OK) == 0;
}

// EACP_WEBKIT_HELPER names it outright (tests, development); otherwise it
// sits beside the module this copy of eacp is in, so an app and a plugin
// bundle each carry their own, and a build tree falls back on where it built.
std::string findHelper()
{
    if (auto named = getEnvValue(helperOverrideVariable); !named.empty())
        return named;

    auto module = Plugins::getProductModulePath();

    if (!module.empty())
    {
        auto beside = std::string {(module.parentDirectory() / helperName).c_str()};

        if (isExecutableFile(beside))
            return beside;
    }

#if defined(EACP_WEBKIT_HELPER_BUILD_PATH)
    if (isExecutableFile(EACP_WEBKIT_HELPER_BUILD_PATH))
        return EACP_WEBKIT_HELPER_BUILD_PATH;
#endif

    return {};
}

bool hasX11Display()
{
    return !getEnvValue("DISPLAY").empty();
}

// Helpers that were asked to end and have not been reaped yet. Each is polled
// with WNOHANG from the loop, so nothing ever waits on one: a helper that
// lingers is sent SIGTERM, then SIGKILL. Immortal, and idle with no loop to
// poll from, because a WebView may be destroyed during exit(), after this and
// the callAfter scheduler would otherwise be gone; such a helper still ends on
// the closed socket.
class HelperReaper
{
public:
    static HelperReaper& get() { return Singleton::getImmortal<HelperReaper>(); }

    void reap(pid_t pid)
    {
        if (pid <= 0 || tryReap(pid) || !Threads::isEventLoopRunning())
            return;

        pending.push_back({pid, 0});
        schedule();
    }

private:
    struct Pending
    {
        pid_t pid = -1;
        int polls = 0;
    };

    static bool tryReap(pid_t pid)
    {
        auto status = 0;
        auto result = ::waitpid(pid, &status, WNOHANG);

        return result == pid || (result < 0 && errno == ECHILD);
    }

    void schedule()
    {
        if (scheduled || pending.empty())
            return;

        scheduled = true;
        Threads::callAfter(reapPollInterval, [this] { poll(); });
    }

    void poll()
    {
        scheduled = false;

        std::erase_if(pending,
                      [](Pending& helper)
                      {
                          if (tryReap(helper.pid))
                              return true;

                          ++helper.polls;

                          if (helper.polls == reapTerminateAfter)
                              ::kill(helper.pid, SIGTERM);
                          else if (helper.polls == reapKillAfter)
                              ::kill(helper.pid, SIGKILL);

                          return false;
                      });

        schedule();
    }

    std::vector<Pending> pending;
    bool scheduled = false;
};

struct LaunchedHelper
{
    pid_t pid = -1;
    int socket = -1;
    std::string error;
};

std::vector<char*> pointersTo(std::vector<std::string>& strings)
{
    auto pointers = std::vector<char*> {};

    for (auto& text: strings)
        pointers.push_back(text.data());

    pointers.push_back(nullptr);
    return pointers;
}

// The helper's end of the socketpair becomes its descriptor 3, the one thing
// it inherits beside stdio: the pair is close-on-exec, and dup2 clears that
// on the copy.
LaunchedHelper launchHelper(const std::string& path)
{
    if (path.empty())
        return {.error = "the WebKit helper (eacp-webkit-helper) was not found"};

    int ends[2] = {-1, -1};

    if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0)
        return {.error = std::string {"socketpair failed: "} + std::strerror(errno)};

    auto ourEnd = Posix::UniqueFd {ends[0]};
    auto helperEnd = Posix::UniqueFd {ends[1]};

    auto arguments =
        std::vector<std::string> {path, "--fd", std::to_string(helperDescriptor)};
    auto argumentPointers = pointersTo(arguments);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, helperEnd.get(), helperDescriptor);

    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);

    sigset_t noSignals;
    sigemptyset(&noSignals);
    posix_spawnattr_setsigmask(&attributes, &noSignals);

    sigset_t defaultSignals;
    sigemptyset(&defaultSignals);
    sigaddset(&defaultSignals, SIGPIPE);
    sigaddset(&defaultSignals, SIGTERM);
    posix_spawnattr_setsigdefault(&attributes, &defaultSignals);
    posix_spawnattr_setflags(&attributes,
                             POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);

    auto launched = LaunchedHelper {};
    auto result = ::posix_spawn(&launched.pid,
                                path.c_str(),
                                &actions,
                                &attributes,
                                argumentPointers.data(),
                                environ);

    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    helperEnd.reset();

    if (result != 0)
        return {.error = "could not start " + path + ": " + std::strerror(result)};

    launched.socket = ourEnd.release();
    return launched;
}

// The engine in eacp-webkit-helper. Requests that expect an answer and are
// still open when the helper goes are answered with an error, so a crash
// never leaves a callback waiting; so is every one made after it.
class HelperEngine final : public WebEngine::Engine
{
public:
    HelperEngine()
    {
        auto launched = launchHelper(findHelper());
        pid = launched.pid;
        launchError = launched.error;

        remote = std::make_unique<WebEngine::RemoteEngine>(launched.socket);
        remote->onEvent = [this](WebEngine::Event event)
        { received(std::move(event)); };
        remote->onDisconnected = [this] { helperGone(); };

        if (pid < 0)
        {
            viewFailed = true;
            deliverLater(WebEngine::ViewFailed {launchError});
        }
    }

    ~HelperEngine() override
    {
        remote->send(WebEngine::Shutdown {});
        remote.reset();
        HelperReaper::get().reap(pid);
    }

    void send(WebEngine::Command command) override
    {
        if (!remote->isConnected())
        {
            answerWithoutHelper(command);
            return;
        }

        track(command);
        remote->send(std::move(command));
    }

    std::function<void()> onHelperGone = [] {};

private:
    void track(const WebEngine::Command& command)
    {
        if (auto* script = std::get_if<WebEngine::EvaluateScript>(&command))
        {
            if (script->id != 0)
                openScripts.insert(script->id);
        }
        else if (auto* snapshot = std::get_if<WebEngine::TakeSnapshot>(&command))
        {
            openSnapshots.insert(snapshot->id);
        }
    }

    void received(WebEngine::Event event)
    {
        if (auto* result = std::get_if<WebEngine::ScriptResult>(&event))
            openScripts.erase(result->id);
        else if (auto* snapshot = std::get_if<WebEngine::SnapshotResult>(&event))
            openSnapshots.erase(snapshot->id);
        else if (std::holds_alternative<WebEngine::ViewCreated>(event))
            viewCreated = true;
        else if (std::holds_alternative<WebEngine::ViewFailed>(event))
            viewFailed = true;

        onEvent(std::move(event));
    }

    // Runs on a loop turn of its own (RemoteEngine defers it), so every
    // callback below may destroy the WebView: each is the last thing done.
    void helperGone()
    {
        HelperReaper::get().reap(std::exchange(pid, -1));

        auto events = std::vector<WebEngine::Event> {};

        for (auto id: std::exchange(openScripts, {}))
            events.push_back(WebEngine::ScriptResult {id, {}, helperGoneError});

        for (auto id: std::exchange(openSnapshots, {}))
            events.push_back(WebEngine::SnapshotResult {id, helperGoneError, {}});

        if (!viewCreated && !viewFailed)
            events.push_back(WebEngine::ViewFailed {
                launchError.empty() ? "the WebKit helper exited before it made a "
                                      "web view"
                                    : launchError});
        else if (viewCreated)
            events.push_back(WebEngine::WebProcessTerminated {helperGoneError});

        onHelperGone();

        for (auto& event: events)
            deliverLater(std::move(event));
    }

    void answerWithoutHelper(const WebEngine::Command& command)
    {
        if (auto* script = std::get_if<WebEngine::EvaluateScript>(&command))
        {
            if (script->id != 0)
                deliverLater(
                    WebEngine::ScriptResult {script->id, {}, helperGoneError});
        }
        else if (auto* snapshot = std::get_if<WebEngine::TakeSnapshot>(&command))
        {
            deliverLater(
                WebEngine::SnapshotResult {snapshot->id, helperGoneError, {}});
        }
    }

    void deliverLater(WebEngine::Event event)
    {
        Threads::callAsync(
            [token = std::weak_ptr<bool> {alive}, this, event = std::move(event)]
            {
                if (!token.expired())
                    onEvent(event);
            });
    }

    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    std::unique_ptr<WebEngine::RemoteEngine> remote;
    pid_t pid = -1;
    std::string launchError;
    bool viewCreated = false;
    bool viewFailed = false;
    std::unordered_set<WebEngine::RequestId> openScripts;
    std::unordered_set<WebEngine::RequestId> openSnapshots;
};

void warnAboutWaylandOnce()
{
    LOG_ONCE("WebView: this WebView is in a Wayland window, which the WebKitGTK "
             "helper cannot be embedded in, so its page is not shown. An app "
             "with a WebView runs on the X11 backend: EACP_WINDOW_SYSTEM=x11.");
}

// The page on screen: the helper's GtkPlug inside this NativeChildSurface's
// container, once the WebView is in an X11 window. Until then the surface
// looks for one whenever the WebView is resized or shown, and every quarter
// second while it is in no window at all.
class GtkSurface final : public LinuxWebSurface
{
public:
    GtkSurface(WebView& ownerToUse, WebEngine::Engine& engineToUse)
        : owner(ownerToUse)
        , engine(engineToUse)
    {
        container.onBackingScaleChanged = [this](float scale)
        {
            if (embedded)
                engine.send(WebEngine::SetScale {scale});
        };

        owner.addSubview(container);
    }

    ~GtkSurface() override { owner.removeSubview(container); }

    void resized() override
    {
        container.setBounds(owner.getLocalBounds());

        auto bounds = owner.getLocalBounds();
        auto size = WebEngine::SetViewSize {(int) bounds.w, (int) bounds.h};

        if (size.width != sentSize.width || size.height != sentSize.height)
        {
            sentSize = size;
            engine.send(size);
        }

        tryEmbed();
    }

    void setVisible(bool) override { tryEmbed(); }

    void setFocused(bool) override {}

    void viewCreated(std::int64_t) override
    {
        viewReady = true;
        tryEmbed();
    }

    // The page's last frame would otherwise stay on screen in the container
    // after the process drawing it is gone; hidden, the window under it
    // shows instead.
    void helperGone()
    {
        gone = true;
        container.setVisible(false);
    }

private:
    void tryEmbed()
    {
        if (embedded || gone || !viewReady)
            return;

        if (auto* handle = container.getNativeParentHandle())
        {
            embedded = true;
            engine.send(
                WebEngine::EmbedInto {(std::int64_t) (std::uintptr_t) handle});
            engine.send(WebEngine::SetScale {container.backingScale()});
            return;
        }

        auto* window = linuxWindowForView(owner);

        if (window == nullptr)
        {
            pollForWindow();
            return;
        }

        if (window->nativeSurface.kind == NativeSurfaceHandle::Kind::Wayland)
            warnAboutWaylandOnce();
    }

    void pollForWindow()
    {
        if (polling)
            return;

        polling = true;

        Threads::callAfter(embedPollInterval,
                           [token = std::weak_ptr<bool> {alive}, this]
                           {
                               if (token.expired())
                                   return;

                               polling = false;
                               tryEmbed();
                           });
    }

    WebView& owner;
    WebEngine::Engine& engine;
    NativeChildSurface container;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    WebEngine::SetViewSize sentSize {-1, -1};
    bool viewReady = false;
    bool embedded = false;
    bool polling = false;
    bool gone = false;
};
} // namespace

LinuxWebViewBackend
    makeLinuxWebViewBackend(WebView& owner,
                            const WebEngine::CreateView& settings,
                            std::function<void(WebEngine::Event)> onEvent)
{
    auto engine = std::make_unique<HelperEngine>();
    auto surface = std::make_unique<GtkSurface>(owner, *engine);

    engine->onEvent = std::move(onEvent);
    engine->onHelperGone = [view = surface.get()] { view->helperGone(); };
    engine->send(settings);

    auto backend = LinuxWebViewBackend {};
    backend.engine = std::move(engine);
    backend.surface = std::move(surface);
    return backend;
}

bool isLinuxWebViewRuntimeAvailable()
{
    static const auto helperFound = !findHelper().empty();

    return helperFound && hasX11Display()
           && linuxPreferredWindowSystem() != LinuxWindowSystem::Wayland;
}
} // namespace eacp::Graphics::detail

// A copy that links eacp-webview prefers X11 for its windows, since a page can
// only be embedded in an X11 one. Nothing calls into this; the link keeps it
// (--undefined=eacpWebViewLinuxPrefersX11 in eacp-webview's CMakeLists.txt).
extern "C" const bool eacpWebViewLinuxPrefersX11 =
    (eacp::Graphics::linuxPreferX11(), true);
