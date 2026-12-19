#pragma once

#include "../Utils/Common.h"

namespace eacp::Haptics
{
enum class Impact
{
    light,
    medium,
    heavy,
    soft,
    rigid
};

enum class Notification
{
    success,
    warning,
    error
};

struct Feedback
{
    enum class Kind
    {
        impact,
        selection,
        notification,
        transient
    };

    Kind kind = Kind::impact;
    Impact impact = Impact::medium;
    Notification notification = Notification::success;

    // 0 to 1; out of range is clamped, NaN is 0.
    float intensity = 1.f;
    float sharpness = 0.5f;
};

// Playing where this is false does nothing.
bool isAvailable();

// Any thread; return at once. Played before returning on the main thread,
// else on a later turn of the main loop.
void impact(Impact style = Impact::medium, float intensity = 1.f);
void selection();
void notify(Notification type);
void transient(float intensity, float sharpness = 0.5f);
void play(const Feedback& feedback);

// Optional: call ahead of an expected tap, e.g. as a touch begins.
void prepare();

// Called on the main thread in place of the platform.
using Player = std::function<void(const Feedback& feedback)>;

// Any thread; nullptr restores the platform's own.
void setPlayer(Player player);

namespace Detail
{
float clampUnit(float value);
Feedback resolve(const Feedback& feedback);
Impact impactForTransient(float intensity, float sharpness);

enum class MacPattern
{
    generic,
    alignment,
    levelChange
};

MacPattern macPatternFor(const Feedback& feedback);

// Main thread only.
bool nativeIsAvailable();
void playNative(const Feedback& feedback);
void prepareNative();
} // namespace Detail
} // namespace eacp::Haptics
