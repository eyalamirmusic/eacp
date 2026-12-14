#include "ScreenAwake-Android.h"
#include "ScreenAwake.h"
#include "../Threads/Mutex.h"

#include <android/native_activity.h>
#include <android/window.h>

// ANativeActivity_setWindowFlags hands the change to the activity's UI thread,
// where Window.addFlags has to run, so it is safe from the app's own thread.

namespace eacp::Apps
{
namespace
{
struct AwakeActivity
{
    void apply()
    {
        if (activity == nullptr)
            return;

        if (awake)
            ANativeActivity_setWindowFlags(activity, AWINDOW_FLAG_KEEP_SCREEN_ON, 0);
        else
            ANativeActivity_setWindowFlags(activity, 0, AWINDOW_FLAG_KEEP_SCREEN_ON);
    }

    Threads::Mutex mutex;
    ANativeActivity* activity = nullptr;
    bool awake = false;
};

AwakeActivity& awakeActivity()
{
    static auto instance = AwakeActivity {};
    return instance;
}
} // namespace

void setScreenAwakeActivity(ANativeActivity* activity)
{
    auto& state = awakeActivity();
    auto lock = Threads::ScopedLock {state.mutex};
    state.activity = activity;

    if (state.awake)
        state.apply();
}

namespace Detail
{
bool platformCanKeepScreenAwake()
{
    return true;
}

void setPlatformScreenAwake(bool awake)
{
    auto& state = awakeActivity();
    auto lock = Threads::ScopedLock {state.mutex};
    state.awake = awake;
    state.apply();
}
} // namespace Detail
} // namespace eacp::Apps
