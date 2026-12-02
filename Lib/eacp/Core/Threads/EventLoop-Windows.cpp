#include "../Utils/UniqueHandle-Windows.h"

#include "EventLoop.h"
#include "CallAfter.h"
#include "Mutex.h"
#include "Thread.h"
#include "ThreadUtils-Windows.h"
#include "../App/App.h"
#include "../Plugins/ModuleInfo.h"
#include "../Utils/Environment.h"
#include "../Utils/Singleton.h"
#include "../Utils/Strings.h"

#include <atomic>
#include <tlhelp32.h>

namespace eacp::Threads
{

// Custom message that stopEventLoop posts to wake / break the
// innermost runFor. Independent of WM_QUIT (which signals "exit the
// whole process / outer run") so an inner pump can settle without
// tearing down the program.
constexpr UINT WM_EACP_STOP_LOOP = WM_APP + 0x42E0;

// Wake-up posted by EventLoop::call to make the pump drain its
// pending-callback queue. Posted to a dedicated message-only window
// (see messageWindow) rather than the thread or the WinRT
// DispatcherQueue: a window message is caught by our PeekMessage loop
// (so nested runFor pumps and co_awaited callAsync continuations still
// work) AND is dispatched by foreign modal loops — the move/size loop,
// menus, modal dialogs — so deferred work doesn't starve while one of
// those is on screen.
constexpr UINT WM_EACP_RUN_PENDING = WM_APP + 0x42E1;

struct EventLoopState
{
    // Loop-ownership marker: non-zero only while run()/runFor owns the pump.
    // quit()/stopEventLoop() post WM_QUIT through it, so a hosted plugin
    // (which never sets it) can't quit the host's loop.
    std::atomic<DWORD> loopThreadId {0};

    // Message-only window that EventLoop::call posts WM_EACP_RUN_PENDING to.
    // Owned by the loop thread (created in initLoopThread, destroyed in
    // run()'s teardown). Read from worker threads in EventLoop::call —
    // PostMessage is thread-safe, so an atomic handle is enough.
    std::atomic<HWND> messageWindow {nullptr};
};

static EventLoopState& getEventLoopState()
{
    return Singleton::get<EventLoopState>();
}

static thread_local int runForDepth = 0;

// runForDepth across every thread, so isEventLoopRunning() asked on a worker
// sees the loop thread's nested pumps, which are what its callAsync reaches.
static std::atomic<int> runForDepthInProcess {0};

struct PendingCallbacks
{
    void run()
    {
        // Snap the queue under the lock, then run callbacks outside it
        // so user code can re-enter (e.g. callAsync from inside a
        // callback won't deadlock on the RecursiveMutex but also
        // won't be processed in this pass).
        auto fired = Vector<Callback> {};
        {
            auto guard = ScopedRecursiveLock {mutex};
            fired.assign(pendingCallbacks.begin(), pendingCallbacks.end());
            pendingCallbacks.clear();
        }
        for (auto& cb: fired)
            cb();
    }

    void add(const Callback& cb)
    {
        auto guard = ScopedRecursiveLock {mutex};
        pendingCallbacks.add(cb);
    }

    void clear()
    {
        auto guard = ScopedRecursiveLock {mutex};
        pendingCallbacks.clear();
    }

    RecursiveMutex mutex;
    Vector<Callback> pendingCallbacks;
};

PendingCallbacks& getPendingCallbacks()
{
    return Singleton::get<PendingCallbacks>();
}

static LRESULT CALLBACK messageWindowProc(HWND hwnd,
                                          UINT msg,
                                          WPARAM wParam,
                                          LPARAM lParam)
{
    if (msg == WM_EACP_RUN_PENDING)
    {
        getPendingCallbacks().run();
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// Every eacp copy in the process posts the same WM_EACP_RUN_PENDING id, so
// only the thread-message fallback is unambiguously this copy's. One addressed
// to a window must be dispatched: to this copy's messageWindowProc, or to
// another copy's (a plugin DLL's) whose callbacks would otherwise never run.
static bool isRunPendingThreadMessage(const MSG& msg)
{
    return msg.message == WM_EACP_RUN_PENDING && msg.hwnd == nullptr;
}

// The message-only window's class: registered once per copy against this
// image's HINSTANCE, and unregistered by detachCurrentThreadAsMain, since a class
// whose procedure lives in an unloaded image would otherwise stay registered
// under this copy's name and a reloaded copy would dispatch into the old one.
struct MessageWindowClass
{
    std::wstring name =
        Plugins::getUniqueWindowClassName(L"EACPEventLoopMessageWindow");
    bool registered = false;
};

static MessageWindowClass& getMessageWindowClass()
{
    return Singleton::get<MessageWindowClass>();
}

static void ensureMessageWindow()
{
    if (getEventLoopState().messageWindow.load())
        return;

    auto& windowClass = getMessageWindowClass();

    if (!windowClass.registered)
    {
        auto wc = WNDCLASSEXW {};
        wc.cbSize = sizeof(WNDCLASSEXW);
        wc.lpfnWndProc = messageWindowProc;
        wc.hInstance = (HINSTANCE) Plugins::getCurrentModuleHandle();
        wc.lpszClassName = windowClass.name.c_str();
        windowClass.registered = RegisterClassExW(&wc) != 0;
    }

    getEventLoopState().messageWindow =
        CreateWindowExW(0,
                        windowClass.name.c_str(),
                        L"",
                        0,
                        0,
                        0,
                        0,
                        0,
                        HWND_MESSAGE,
                        nullptr,
                        (HINSTANCE) Plugins::getCurrentModuleHandle(),
                        nullptr);
}

static void destroyMessageWindow()
{
    if (auto hwnd = getEventLoopState().messageWindow.exchange(nullptr))
        DestroyWindow(hwnd);
}

static void unregisterMessageWindowClass()
{
    auto& windowClass = getMessageWindowClass();

    if (!windowClass.registered)
        return;

    UnregisterClassW(windowClass.name.c_str(),
                     (HINSTANCE) Plugins::getCurrentModuleHandle());
    windowClass.registered = false;
}

// An IDE like CLion, when NOT emulating a terminal, launches the app under a
// helper process and — on "Stop" — kills that helper rather than the app. That
// orphans the app: it gets no WM_CLOSE and no console event (a WebView app in
// particular just keeps running, since WebView2 keeps a message pump alive). So
// tie our lifetime to the launching process: when it exits, quit as if the
// window had been closed.
//
// Gated to non-distribution builds at the call site: a shipped app must never
// quit just because whatever launched it exited — an updater that launches-and-
// exits, or even Explorer restarting after a crash, would otherwise take it down.
static DWORD getParentProcessId()
{
    const auto snapshot =
        Windows::UniqueHandle {CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)};
    if (!snapshot)
        return 0;

    auto entry = PROCESSENTRY32W {};
    entry.dwSize = sizeof(entry);
    auto self = GetCurrentProcessId();

    if (Process32FirstW(snapshot.get(), &entry))
        do
        {
            if (entry.th32ProcessID == self)
                return entry.th32ParentProcessID;
        } while (Process32NextW(snapshot.get(), &entry));

    return 0;
}

// Same graceful quit the window's close button drives; callAsync posts to the
// message-only window (thread-safe) so teardown runs on the main thread.
static void CALLBACK quitOnParentDeath(void*, BOOLEAN)
{
    callAsync([] { getEventLoop().quit(); });
}

// The parent's handle and the thread-pool wait on it. A wait rather than a
// thread of our own: the loop starts no thread through the C runtime, which a
// short-lived program built with the static runtime could otherwise leave
// still starting as it exits, entering the runtime after exit() has shut it
// down. Both are kept so a detaching copy can take the wait down before its
// image, which holds the callback, is unmapped.
struct ParentDeathWatchdog
{
    Mutex mutex;
    HANDLE parent = nullptr;
    HANDLE wait = nullptr;

    // runFor re-enters initLoopThread on every pass of a nested pump; one
    // attempt per attach is enough, whether or not it found a parent to watch.
    bool attempted = false;
};

static ParentDeathWatchdog& getParentDeathWatchdog()
{
    return Singleton::get<ParentDeathWatchdog>();
}

static void startParentDeathWatchdog(ParentDeathWatchdog& watchdog)
{
    auto parentPid = getParentProcessId();
    if (parentPid == 0)
        return;

    auto parent = Windows::UniqueHandle {OpenProcess(SYNCHRONIZE, FALSE, parentPid)};
    if (!parent)
        return;

    // If the parent has already exited (e.g. a spawn-and-exit launcher), the
    // process the IDE actually tracks is elsewhere — don't watch, or we'd quit a
    // legitimately-running app immediately.
    if (WaitForSingleObject(parent.get(), 0) != WAIT_TIMEOUT)
        return;

    auto wait = HANDLE {};

    if (!RegisterWaitForSingleObject(&wait,
                                     parent.get(),
                                     quitOnParentDeath,
                                     nullptr,
                                     INFINITE,
                                     WT_EXECUTEONLYONCE))
        return;

    watchdog.parent = parent.release();
    watchdog.wait = wait;
}

static void installParentDeathWatchdog()
{
    auto& watchdog = getParentDeathWatchdog();
    auto lock = ScopedLock {watchdog.mutex};

    if (watchdog.attempted)
        return;

    watchdog.attempted = true;
    startParentDeathWatchdog(watchdog);
}

// Blocking: a callback already running finishes before this returns, so none
// is left in code that is about to be unmapped. A later loop pass watches
// again.
static void stopParentDeathWatchdog()
{
    auto& watchdog = getParentDeathWatchdog();
    auto lock = ScopedLock {watchdog.mutex};

    if (watchdog.wait != nullptr)
        UnregisterWaitEx(watchdog.wait, INVALID_HANDLE_VALUE);

    if (watchdog.parent != nullptr)
        CloseHandle(watchdog.parent);

    watchdog.wait = nullptr;
    watchdog.parent = nullptr;
    watchdog.attempted = false;
}

namespace
{
void initLoopThread()
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // A single-threaded (STA) apartment, as WebView2, the shell dialogs and
    // DirectComposition all expect. This was winrt::init_apartment; plain COM
    // now that the compositor no longer pulls cppwinrt into Core.
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    initMainThread();
    getEventLoopState().loopThreadId = GetCurrentThreadId();
    ensureMessageWindow();

    // Dev convenience only, never in a signed/shipped build (see the watchdog's
    // note): quit when the process that launched us exits, so an IDE "Stop" that
    // kills its launcher helper rather than the app still takes the app down.
    if (!Apps::isDistributionSigned())
        installParentDeathWatchdog();

    // Any callbacks queued before the loop existed will have been buffered
    // in PendingCallbacks; nudge the pump to drain them on the next
    // iteration.
    PostMessageW(
        getEventLoopState().messageWindow.load(), WM_EACP_RUN_PENDING, 0, 0);
}
} // namespace

void EventLoop::run()
{
    initLoopThread();

    // Loop ownership is advertised through the process environment so it
    // crosses eacp copies: a plugin-hosted app's quit reads it to know the
    // running loop is eacp's to stop (see stopProcessRootLoop). The thread
    // id rides along because WM_QUIT must target the pumping thread.
    setEnv("EACP_ROOT_LOOP", "1");
    setEnv("EACP_ROOT_LOOP_THREAD", std::to_string(GetCurrentThreadId()));

    // Outer run exits only on WM_QUIT — never on WM_EACP_STOP_LOOP, so
    // nested runFor calls can settle without taking the whole process
    // down with them.
    while (true)
    {
        auto msg = MSG();
        auto result = GetMessage(&msg, nullptr, 0, 0);

        if (result == 0 || result == -1)
            break;

        if (isRunPendingThreadMessage(msg))
        {
            getPendingCallbacks().run();
            continue;
        }

        if (msg.message == WM_EACP_STOP_LOOP)
            continue;

        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    setEnv("EACP_ROOT_LOOP", "0");
    getEventLoopState().loopThreadId = 0;
    destroyMessageWindow();

    shutdownMainThread();
}

bool EventLoop::runFor(Time::MS timeout)
{
    initLoopThread();

    runForDepth++;
    runForDepthInProcess++;
    auto popDepth = std::shared_ptr<void> {nullptr,
                                           [](void*)
                                           {
                                               runForDepth--;
                                               runForDepthInProcess--;
                                           }};

    auto deadline = Time::Deadline {timeout};
    auto timedOut = false;
    auto running = true;

    while (running)
    {
        if (deadline.expired())
        {
            timedOut = true;
            break;
        }

        auto remaining = deadline.remaining().count;

        auto wait = MsgWaitForMultipleObjectsEx(
            0, nullptr, (DWORD) remaining, QS_ALLINPUT, MWMO_INPUTAVAILABLE);

        if (wait == WAIT_TIMEOUT)
        {
            timedOut = true;
            break;
        }

        auto msg = MSG();
        while (!deadline.expired() && PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            if (msg.message == WM_QUIT)
            {
                // Re-post so the outer run() also sees it and shuts the
                // process down cleanly; meanwhile break out of this
                // inner pump.
                PostQuitMessage(static_cast<int>(msg.wParam));
                running = false;
                break;
            }

            if (isRunPendingThreadMessage(msg))
            {
                getPendingCallbacks().run();
                continue;
            }

            if (msg.message == WM_EACP_STOP_LOOP)
            {
                running = false;
                break;
            }

            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }

    return !timedOut;
}

void EventLoop::quit()
{
    // Outer-run quit: post WM_QUIT so GetMessage in run() returns 0
    // and the loop exits. Inner runFor calls will also see it (via
    // PeekMessage) and unwind, re-posting WM_QUIT on their way out so
    // the outer run still gets it.
    auto id = getEventLoopState().loopThreadId.load();
    if (id != 0)
        PostThreadMessageW(id, WM_QUIT, 0, 0);
}

bool isEventLoopRunning()
{
    return runForDepth > 0 || runForDepthInProcess > 0
           || getEnvFlag("EACP_ROOT_LOOP");
}

void stopProcessRootLoop()
{
    if (!getEnvFlag("EACP_ROOT_LOOP"))
        return;

    auto thread = Strings::tryParse<DWORD>(getEnvValue("EACP_ROOT_LOOP_THREAD"));

    if (thread)
        PostThreadMessageW(*thread, WM_QUIT, 0, 0);
}

void EventLoop::call(Callback func)
{
    getPendingCallbacks().add(func);

    // Hosted copy (eacp inside a dlopen'd plugin — no run()/initLoopThread
    // ever happens): the first callAsync on the UI thread creates the
    // message-only window, whose messages the HOST's pump then dispatches
    // into this copy's messageWindowProc. Off-thread first use stays
    // buffered until attachCurrentThreadAsMain or a Window/EmbeddedView
    // brings the window up.
    if (getEventLoopState().messageWindow.load() == nullptr && isMainThread())
        ensureMessageWindow();

    // Wake the pump so it drains the callback list on the next tick.
    // Posting to our message-only window means the wake survives foreign
    // modal loops. Before the window exists we fall back to a thread
    // message; if neither is up yet the callback stays buffered and
    // initLoopThread() drains it once the loop starts.
    if (auto hwnd = getEventLoopState().messageWindow.load())
        PostMessageW(hwnd, WM_EACP_RUN_PENDING, 0, 0);
    else if (auto id = getEventLoopState().loopThreadId.load())
        PostThreadMessageW(id, WM_EACP_RUN_PENDING, 0, 0);
}

// Consumed by async callbacks that want to unblock the blocking caller
// of runEventLoopFor (e.g. an evaluateJavaScript completion handler
// signalling that the result is ready). When called from inside a
// nested runFor we only unwind that inner pump, leaving the outer
// run() alive so Apps::quit's queued stop still has a chance to run;
// when called from outside any runFor we PostQuitMessage so the
// outer run exits.
void stopEventLoop()
{
    auto id = getEventLoopState().loopThreadId.load();
    if (id == 0)
        return;

    if (runForDepth > 0)
        PostThreadMessageW(id, WM_EACP_STOP_LOOP, 0, 0);
    else
        PostThreadMessageW(id, WM_QUIT, 0, 0);
}

void scheduleStartup(const Callback& func)
{
    callAsync(func);
}

// Deliberately does NOT touch loopThreadId: that is the loop-ownership
// marker quit()/stopEventLoop() post WM_QUIT through, and a hosted plugin
// must never be able to quit the host's loop.
void attachCurrentThreadAsMain()
{
    setCurrentThreadAsMainFallback();
    ensureMessageWindow();

    // Drain anything buffered before the wake channel existed.
    if (auto hwnd = getEventLoopState().messageWindow.load())
        PostMessageW(hwnd, WM_EACP_RUN_PENDING, 0, 0);
}

// The shutdown callbacks first (app-scoped objects, the shared pool, launched
// threads), then the scheduler, which none of those threads can now start
// again, and the parent watch, so nothing of ours posts to the window while it
// goes; a message already posted to a destroyed window is
// discarded by the system. The main-thread marker stays: destructors that run
// while the image unloads still assert they are on it.
void detachCurrentThreadAsMain()
{
    Apps::Detail::runShutdownCallbacks();
    stopCallAfterScheduler();
    stopParentDeathWatchdog();
    stopLiveTimers();
    destroyMessageWindow();
    unregisterMessageWindowClass();
    getPendingCallbacks().clear();
}

} // namespace eacp::Threads
