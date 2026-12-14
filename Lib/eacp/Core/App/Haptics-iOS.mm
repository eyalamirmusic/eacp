#import <CoreHaptics/CoreHaptics.h>
#import <UIKit/UIKit.h>

#include "Haptics.h"
#include "../ObjC/ObjC.h"

#include <array>
#include <atomic>

namespace eacp::Haptics
{
namespace
{
UIImpactFeedbackStyle nativeStyle(Impact style)
{
    switch (style)
    {
        case Impact::light:
            return UIImpactFeedbackStyleLight;
        case Impact::heavy:
            return UIImpactFeedbackStyleHeavy;
        case Impact::soft:
            return UIImpactFeedbackStyleSoft;
        case Impact::rigid:
            return UIImpactFeedbackStyleRigid;
        case Impact::medium:
            break;
    }

    return UIImpactFeedbackStyleMedium;
}

UINotificationFeedbackType nativeType(Notification type)
{
    switch (type)
    {
        case Notification::warning:
            return UINotificationFeedbackTypeWarning;
        case Notification::error:
            return UINotificationFeedbackTypeError;
        case Notification::success:
            break;
    }

    return UINotificationFeedbackTypeSuccess;
}

constexpr auto impactStyles = std::array {
    Impact::light, Impact::medium, Impact::heavy, Impact::soft, Impact::rigid};

// Set by the engine's handlers, which run on its own queue, when it has stopped
// or the haptic server was reset: the next transient starts it again first.
std::atomic<bool>& engineNeedsStart()
{
    static auto needsStart = std::atomic<bool> {true};
    return needsStart;
}

CHHapticEngine* makeEngine()
{
    auto* error = (NSError*) nil;
    auto* engine = [[CHHapticEngine alloc] initAndReturnError:&error];

    if (engine == nil)
        return nil;

    engine.autoShutdownEnabled = YES;
    engine.playsHapticsOnly = YES;
    engine.resetHandler = ^{ engineNeedsStart() = true; };
    engine.stoppedHandler = ^(CHHapticEngineStoppedReason) {
      engineNeedsStart() = true;
    };

    return engine;
}

// The generators and the engine, made on the main thread the first time a tap
// is played and kept for the app's life, so each tap reuses a warmed one.
struct Generators
{
    Generators()
    {
        for (auto index = 0; index < (int) impactStyles.size(); ++index)
            impacts[index] = [[UIImpactFeedbackGenerator alloc]
                initWithStyle:nativeStyle(impactStyles[index])];
    }

    UIImpactFeedbackGenerator* impactFor(Impact style)
    {
        return impacts[(int) style].get();
    }

    void prepareAll()
    {
        for (auto& generator: impacts)
            [generator.get() prepare];

        [selection.get() prepare];
        [notification.get() prepare];
        startEngine();
    }

    bool startEngine()
    {
        if (!engine)
            return false;

        if (!engineNeedsStart().exchange(false))
            return true;

        auto* error = (NSError*) nil;

        if ([engine.get() startAndReturnError:&error])
            return true;

        engineNeedsStart() = true;
        return false;
    }

    bool playTransient(float intensity, float sharpness)
    {
        if (!startEngine())
            return false;

        auto* parameters = @[
            [[[CHHapticEventParameter alloc]
                initWithParameterID:CHHapticEventParameterIDHapticIntensity
                              value:intensity] autorelease],
            [[[CHHapticEventParameter alloc]
                initWithParameterID:CHHapticEventParameterIDHapticSharpness
                              value:sharpness] autorelease]
        ];

        auto* event =
            [[[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticTransient
                                           parameters:parameters
                                         relativeTime:0] autorelease];

        auto* error = (NSError*) nil;
        auto* pattern = [[[CHHapticPattern alloc] initWithEvents:@[event]
                                                      parameters:@[]
                                                           error:&error] autorelease];

        if (pattern == nil)
            return false;

        auto player = [engine.get() createPlayerWithPattern:pattern error:&error];

        if (player == nil)
            return false;

        return [player startAtTime:CHHapticTimeImmediate error:&error];
    }

    std::array<ObjC::Ptr<UIImpactFeedbackGenerator>, impactStyles.size()> impacts;
    ObjC::Ptr<UISelectionFeedbackGenerator> selection {
        [[UISelectionFeedbackGenerator alloc] init]};
    ObjC::Ptr<UINotificationFeedbackGenerator> notification {
        [[UINotificationFeedbackGenerator alloc] init]};
    ObjC::Ptr<CHHapticEngine> engine {makeEngine()};
};

Generators& generators()
{
    static auto instance = Generators {};
    return instance;
}

void playTransient(const Feedback& feedback)
{
    if (generators().playTransient(feedback.intensity, feedback.sharpness))
        return;

    auto style = Detail::impactForTransient(feedback.intensity, feedback.sharpness);
    [generators().impactFor(style) impactOccurredWithIntensity:feedback.intensity];
}
} // namespace

// Core Haptics' own answer for the hardware: false on an iPad and in the
// simulator, which have no Taptic Engine and where UIKit's generators are
// silent too.
bool Detail::nativeIsAvailable()
{
    static const auto available =
        [CHHapticEngine capabilitiesForHardware].supportsHaptics == YES;

    return available;
}

void Detail::playNative(const Feedback& feedback)
{
    switch (feedback.kind)
    {
        case Feedback::Kind::impact:
            [generators().impactFor(feedback.impact)
                impactOccurredWithIntensity:feedback.intensity];
            break;
        case Feedback::Kind::selection:
            [generators().selection.get() selectionChanged];
            break;
        case Feedback::Kind::notification:
            [generators().notification.get()
                notificationOccurred:nativeType(feedback.notification)];
            break;
        case Feedback::Kind::transient:
            playTransient(feedback);
            break;
    }
}

void Detail::prepareNative()
{
    generators().prepareAll();
}
} // namespace eacp::Haptics
