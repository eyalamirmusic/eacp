#pragma once

namespace eacp::Apps
{
// Keeps the display from dimming or sleeping for as long as it lives, and the
// device from idle-sleeping with it. Any number may live at once, from any
// thread: the screen is kept awake while at least one does, and let go when
// the last one goes. A moved-from one holds nothing.
//
// macOS takes an IOKit PreventUserIdleDisplaySleep assertion, iOS sets
// UIApplication's idleTimerDisabled, Windows calls SetThreadExecutionState
// with ES_DISPLAY_REQUIRED, Android sets FLAG_KEEP_SCREEN_ON on the activity's
// window (again on a recreated activity), and the web holds a Screen Wake Lock,
// asked for again whenever the page becomes visible, since the browser drops
// it whenever the page is hidden. Desktop Linux has no backend: there it holds
// nothing, and canKeepScreenAwake() says so.
//
// The platform is told on the main thread: at once when the first holder is
// made or the last one goes there, else on a later turn of the event loop. A
// standalone app keeps the screen awake only while it is in front on iOS,
// Android and the web; the platform lets go when it is not, and the screen is
// kept awake again when it comes back.
class KeepScreenAwake final
{
public:
    KeepScreenAwake();
    ~KeepScreenAwake();

    KeepScreenAwake(KeepScreenAwake&& other) noexcept;
    KeepScreenAwake& operator=(KeepScreenAwake&& other) noexcept;

    KeepScreenAwake(const KeepScreenAwake&) = delete;
    KeepScreenAwake& operator=(const KeepScreenAwake&) = delete;

private:
    bool holding = true;
};

// Whether this platform can keep the screen awake at all. False on desktop
// Linux, and on the web where the browser has no Screen Wake Lock API (node, an
// older browser, a page that is not a secure context). A KeepScreenAwake can
// be made either way; where this is false it holds nothing.
bool canKeepScreenAwake();

// Whether a KeepScreenAwake is alive in this eacp copy right now: what was
// asked for, not whether the platform granted it.
bool isScreenKeptAwake();

namespace Detail
{
// The platform half. The query is safe from any thread; the setter is called on
// the main thread only, and only when the answer changes.
bool platformCanKeepScreenAwake();
void setPlatformScreenAwake(bool awake);
} // namespace Detail
} // namespace eacp::Apps
