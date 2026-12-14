#pragma once

#include "../Utils/Common.h"

namespace eacp::Haptics
{
// UIImpactFeedbackGenerator's styles: a collision between objects of some
// weight (light, medium, heavy) or of some give (soft, rigid).
enum class Impact
{
    light,
    medium,
    heavy,
    soft,
    rigid
};

// UINotificationFeedbackGenerator's outcomes of a task or action.
enum class Notification
{
    success,
    warning,
    error
};

// One tap, as the platform is asked for it.
struct Feedback
{
    enum class Kind
    {
        // `impact` at `intensity`.
        impact,

        // A selection moving to another value, as a picker's detents do.
        selection,

        // `notification`.
        notification,

        // A custom tap of `intensity` and `sharpness`.
        transient
    };

    Kind kind = Kind::impact;
    Impact impact = Impact::medium;
    Notification notification = Notification::success;

    // 0 to 1; out of range is clamped, NaN is 0.
    float intensity = 1.f;
    float sharpness = 0.5f;
};

// Whether this device can play haptics at all, asked at run time: iOS asks
// Core Haptics whether the hardware has a Taptic Engine (an iPhone yes, an iPad
// or the simulator no); macOS is always true, though the tap is only felt
// through a Force Touch trackpad with a finger on it; everywhere else false.
// Playing where it is false does nothing, so callers need not ask first.
bool isAvailable();

// Each returns at once, from any thread. On the main thread the tap is played
// before returning; from any other it is played on a later turn of the main
// thread's loop. There is no result to wait for.
//
// iOS plays them through UIKit's feedback generators, and a transient through
// Core Haptics, falling back to the nearest impact (Detail::impactForTransient)
// at its intensity where Core Haptics cannot play. macOS plays each as the
// NSHapticFeedbackManager pattern Detail::macPatternFor picks, which has no
// intensity. Windows, Linux, Android and the web play nothing.
void impact(Impact style = Impact::medium, float intensity = 1.f);
void selection();
void notify(Notification type);
void transient(float intensity, float sharpness = 0.5f);
void play(const Feedback& feedback);

// Readies the hardware for a tap expected soon, as a touch begins, so the tap
// itself comes without the start-up latency. Optional, and like the rest a
// no-op where haptics are unavailable.
void prepare();

// Plays each tap in place of the platform, handed the feedback resolved (see
// Detail::resolve) on the main thread, whether or not haptics are available:
// how a test sees what an app would have played. nullptr restores the
// platform's own. Safe to call from any thread.
using Player = std::function<void(const Feedback& feedback)>;

void setPlayer(Player player);

namespace Detail
{
// `value` within 0 to 1, NaN as 0.
float clampUnit(float value);

// The feedback with intensity and sharpness clamped.
Feedback resolve(const Feedback& feedback);

// The impact style nearest a transient, where Core Haptics cannot play it: a
// sharp one rigid, a dull one soft, else light, medium or heavy by intensity.
Impact impactForTransient(float intensity, float sharpness);

// NSHapticFeedbackPattern's three, of which macOS plays one per tap.
enum class MacPattern
{
    generic,
    alignment,
    levelChange
};

// selection: alignment; heavy and rigid impacts: levelChange; any other impact
// and every notification: generic; a transient as its impactForTransient.
MacPattern macPatternFor(const Feedback& feedback);

// The platform's own, on the main thread.
bool nativeIsAvailable();
void playNative(const Feedback& feedback);
void prepareNative();
} // namespace Detail
} // namespace eacp::Haptics
