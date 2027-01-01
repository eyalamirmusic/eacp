#include "../Utils/UniqueHandle-Windows.h"

#include "EventLoop.h"
#include "CallAfter.h"
#include "MainThread.h"
#include "Mutex.h"
#include "Thread.h"
#include "ThreadUtils-Windows.h"
#include "../App/App.h"
#include "../App/AppEvents.h"
#include "../App/AppShell.h"
#include "../Plugins/ModuleInfo.h"
#include "../Utils/Environment.h"
#include "../Utils/Singleton.h"
#include "../Utils/Strings.h"

#include <atomic>
#include <tlhelp32.h>

namespace eacp::Threads
{

constexpr UINT WM_EACP_STOP_LOOP = WM_APP + 0x42E0;

constexpr UINT WM_EACP_RUN_PENDING = WM_APP + 0x42E1;

constexpr UINT WM_EACP_QUEUED_END = WM_APP + 0x42E2;

struct EventLoopState
{
    // Non-zero only while run()/runFor owns the pump.
    std::atomic<DWORD> loopThreadId {0};

    std::atomic<bool> rootRunActive {false};

    // Created and destroyed on the loop thread, read from any thread.
    std::atomic<HWND> messageWindow {nullptr};
};

static EventLoopState& getEventLoopState()
{
    return Singleton::get<EventLoopState>();
}

static thread_local int runForDepth = 0;

static std::atomic<int> runForDepthInProcess {0};

struct PendingCallbacks
{
    void run()
    {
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

static bool isRunPendingThreadMessage(const MSG& msg)
{
    return msg.message == WM_EACP_RUN_PENDING && msg.hwnd == nullptr;
}

struct QueuedMessagesPass
{
    WPARAM id = 0;
    bool reachedEnd = false;
    QueuedMessagesPass* outer = nullptr;
};

static thread_local QueuedMessagesPass* innermostQueuedPass = nullptr;
static thread_local WPARAM lastQueuedPassId = 0;

static LPARAM thisCopysQueuedEndTag()
{
    return reinterpret_cast<LPARAM>(&getEventLoopState());
}

static bool isQueuedEndMarker(const MSG& msg)
{
    return msg.message == WM_EACP_QUEUED_END && msg.hwnd == nullptr
           && msg.lParam == thisCopysQueuedEndTag();
}

static void markQueuedPassEnded(const MSG& msg)
{
    for (auto* pass = innermostQueuedPass; pass != nullptr; pass = pass->outer)
        if (pass->id == msg.wParam)
            pass->reachedEnd = true;
}

struct ScopedQueuedMessagesPass
{
    ScopedQueuedMessagesPass()
    {
        pass.id = ++lastQueuedPassId;
        pass.outer = innermostQueuedPass;
        innermostQueuedPass = &pass;

        PostThreadMessageW(GetCurrentThreadId(),
                           WM_EACP_QUEUED_END,
                           pass.id,
                           thisCopysQueuedEndTag());
    }

    ~ScopedQueuedMessagesPass() { innermostQueuedPass = pass.outer; }

    ScopedQueuedMessagesPass(const ScopedQueuedMessagesPass&) = delete;
    ScopedQueuedMessagesPass& operator=(const ScopedQueuedMessagesPass&) = delete;

    QueuedMessagesPass pass;
};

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

// Asked when the parent exits, not at install: the app's constructor, where an app
// opts out, runs after the watchdog is installed.
static void CALLBACK quitOnParentDeath(void*, BOOLEAN)
{
    callAsync(
        []
        {
            if (Apps::quitsWithParent())
                getEventLoop().quit();
        });
}

struct ParentDeathWatchdog
{
    Mutex mutex;
    HANDLE parent = nullptr;
    HANDLE wait = nullptr;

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

// Blocks until a callback already running finishes.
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

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    initMainThread();
    getEventLoopState().loopThreadId = GetCurrentThreadId();
    ensureMessageWindow();

    if (!Apps::isDistributionSigned())
        installParentDeathWatchdog();

    PostMessageW(
        getEventLoopState().messageWindow.load(), WM_EACP_RUN_PENDING, 0, 0);
}

// False when the message ends the pump; a WM_QUIT is re-posted.
bool dispatchPumpedMessage(const MSG& msg)
{
    if (msg.message == WM_QUIT)
    {
        PostQuitMessage(static_cast<int>(msg.wParam));
        return false;
    }

    if (msg.message == WM_EACP_STOP_LOOP)
        return false;

    if (isRunPendingThreadMessage(msg))
    {
        getPendingCallbacks().run();
        return true;
    }

    if (isQueuedEndMarker(msg))
    {
        markQueuedPassEnded(msg);
        return true;
    }

    TranslateMessage(&msg);
    DispatchMessage(&msg);
    return true;
}

bool pumpMessagesAlreadyQueued()
{
    auto scope = ScopedQueuedMessagesPass {};
    auto msg = MSG();

    while (!scope.pass.reachedEnd && PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
        if (!dispatchPumpedMessage(msg))
            return false;

    return true;
}

bool pumpMessagesUntil(const Time::Deadline& deadline)
{
    auto msg = MSG();

    while (!deadline.expired() && PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE))
        if (!dispatchPumpedMessage(msg))
            return false;

    return true;
}
} // namespace

void EventLoop::run()
{
    initLoopThread();

    setEnv("EACP_ROOT_LOOP", "1");
    setEnv("EACP_ROOT_LOOP_THREAD", std::to_string(GetCurrentThreadId()));
    getEventLoopState().rootRunActive = true;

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
    getEventLoopState().rootRunActive = false;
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

    if (!pumpMessagesAlreadyQueued())
        return true;

    while (!deadline.expired())
    {
        auto remaining = deadline.remaining().count;

        auto wait = MsgWaitForMultipleObjectsEx(
            0, nullptr, (DWORD) remaining, QS_ALLINPUT, MWMO_INPUTAVAILABLE);

        if (wait == WAIT_TIMEOUT)
            return false;

        if (!pumpMessagesUntil(deadline))
            return true;
    }

    return false;
}

static void postToLoopThread(UINT message)
{
    if (auto id = getEventLoopState().loopThreadId.load())
        PostThreadMessageW(id, message, 0, 0);
}

static void stopOutermostPump()
{
    if (getEventLoopState().rootRunActive)
        postToLoopThread(WM_QUIT);
    else if (runForDepthInProcess > 0)
        postToLoopThread(WM_EACP_STOP_LOOP);
}

void EventLoop::quit()
{
    stopOutermostPump();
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

    if (getEventLoopState().messageWindow.load() == nullptr && isMainThread())
        ensureMessageWindow();

    if (auto hwnd = getEventLoopState().messageWindow.load())
        PostMessageW(hwnd, WM_EACP_RUN_PENDING, 0, 0);
    else if (auto id = getEventLoopState().loopThreadId.load())
        PostThreadMessageW(id, WM_EACP_RUN_PENDING, 0, 0);
}

void stopEventLoop()
{
    if (runForDepth > 0)
        postToLoopThread(WM_EACP_STOP_LOOP);
    else
        stopOutermostPump();
}

void scheduleStartup(const Callback& func)
{
    callAsync(func);
}

void attachCurrentThreadAsMain()
{
    Detail::setCurrentThreadAsMain();
    ensureMessageWindow();

    if (auto hwnd = getEventLoopState().messageWindow.load())
        PostMessageW(hwnd, WM_EACP_RUN_PENDING, 0, 0);
}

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
