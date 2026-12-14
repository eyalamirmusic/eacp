#include "Haptics.h"
#include "../Threads/EventLoop.h"
#include "../Threads/Mutex.h"
#include "../Threads/ThreadUtils.h"

#include <algorithm>
#include <cmath>

namespace eacp::Haptics
{
namespace
{
struct PlayerSlot
{
    Threads::Mutex mutex;
    Player player;
};

PlayerSlot& playerSlot()
{
    static auto slot = PlayerSlot {};
    return slot;
}

Player currentPlayer()
{
    auto& slot = playerSlot();
    auto lock = Threads::ScopedLock {slot.mutex};
    return slot.player;
}

void runOnMainThread(const Callback& func)
{
    if (Threads::isMainThread())
        func();
    else
        Threads::callAsync(func);
}

void playOnMainThread(const Feedback& feedback)
{
    if (auto player = currentPlayer())
    {
        player(feedback);
        return;
    }

    if (Detail::nativeIsAvailable())
        Detail::playNative(feedback);
}

Feedback impactFeedback(Impact style, float intensity)
{
    auto feedback = Feedback {};
    feedback.kind = Feedback::Kind::impact;
    feedback.impact = style;
    feedback.intensity = intensity;
    return feedback;
}
} // namespace

bool isAvailable()
{
    return Detail::nativeIsAvailable();
}

void play(const Feedback& feedback)
{
    auto resolved = Detail::resolve(feedback);
    runOnMainThread([resolved] { playOnMainThread(resolved); });
}

void impact(Impact style, float intensity)
{
    play(impactFeedback(style, intensity));
}

void selection()
{
    auto feedback = Feedback {};
    feedback.kind = Feedback::Kind::selection;
    play(feedback);
}

void notify(Notification type)
{
    auto feedback = Feedback {};
    feedback.kind = Feedback::Kind::notification;
    feedback.notification = type;
    play(feedback);
}

void transient(float intensity, float sharpness)
{
    auto feedback = Feedback {};
    feedback.kind = Feedback::Kind::transient;
    feedback.intensity = intensity;
    feedback.sharpness = sharpness;
    play(feedback);
}

void prepare()
{
    runOnMainThread(
        []
        {
            if (Detail::nativeIsAvailable())
                Detail::prepareNative();
        });
}

void setPlayer(Player player)
{
    auto& slot = playerSlot();
    auto lock = Threads::ScopedLock {slot.mutex};
    slot.player = std::move(player);
}

float Detail::clampUnit(float value)
{
    if (std::isnan(value))
        return 0.f;

    return std::clamp(value, 0.f, 1.f);
}

Feedback Detail::resolve(const Feedback& feedback)
{
    auto resolved = feedback;
    resolved.intensity = clampUnit(feedback.intensity);
    resolved.sharpness = clampUnit(feedback.sharpness);
    return resolved;
}

Impact Detail::impactForTransient(float intensity, float sharpness)
{
    constexpr auto lowerThird = 1.f / 3.f;
    constexpr auto upperThird = 2.f / 3.f;

    auto sharp = clampUnit(sharpness);

    if (sharp >= upperThird)
        return Impact::rigid;

    if (sharp < lowerThird)
        return Impact::soft;

    auto strength = clampUnit(intensity);

    if (strength < lowerThird)
        return Impact::light;

    if (strength < upperThird)
        return Impact::medium;

    return Impact::heavy;
}

static Detail::MacPattern macPatternForImpact(Impact style)
{
    if (style == Impact::heavy || style == Impact::rigid)
        return Detail::MacPattern::levelChange;

    return Detail::MacPattern::generic;
}

Detail::MacPattern Detail::macPatternFor(const Feedback& feedback)
{
    switch (feedback.kind)
    {
        case Feedback::Kind::selection:
            return MacPattern::alignment;
        case Feedback::Kind::impact:
            return macPatternForImpact(feedback.impact);
        case Feedback::Kind::transient:
            return macPatternForImpact(
                impactForTransient(feedback.intensity, feedback.sharpness));
        case Feedback::Kind::notification:
            break;
    }

    return MacPattern::generic;
}
} // namespace eacp::Haptics
