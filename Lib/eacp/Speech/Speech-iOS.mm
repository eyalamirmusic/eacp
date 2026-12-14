#import <AVFoundation/AVFoundation.h>

#include "Speech-Apple.h"

#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/ObjC/Strings.h>

// The app's one AVAudioSession, which an app playing sound through its own
// engine (miniaudio, AVAudioEngine) already owns. AudioSessionPolicy says how
// far Recognizer may go: see Speech.h.

namespace eacp::Speech::Detail
{
namespace
{
bool canRecord(NSString* category)
{
    return [category isEqualToString:AVAudioSessionCategoryPlayAndRecord]
           || [category isEqualToString:AVAudioSessionCategoryRecord];
}

Error sessionError(const std::string& what, NSError* error)
{
    return {ErrorCode::audioSession, what + ": " + Strings::toStdString(error)};
}

bool setRecordingCategory(AVAudioSession* session,
                          NSString* mode,
                          AVAudioSessionCategoryOptions options,
                          NSError** error)
{
    auto withSpeaker = options | AVAudioSessionCategoryOptionDefaultToSpeaker;

    if ([session setCategory:AVAudioSessionCategoryPlayAndRecord
                        mode:mode
                     options:withSpeaker
                       error:error])
        return true;

    return [session setCategory:AVAudioSessionCategoryPlayAndRecord
                           mode:AVAudioSessionModeDefault
                        options:withSpeaker
                          error:error];
}

Callback restorer(NSString* category,
                  NSString* mode,
                  AVAudioSessionCategoryOptions options)
{
    auto previousCategory = ObjC::attachPtr(category);
    auto previousMode = ObjC::attachPtr(mode);

    return [previousCategory, previousMode, options]() mutable
    {
        NSError* error = nil;

        if (![[AVAudioSession sharedInstance] setCategory:previousCategory.get()
                                                     mode:previousMode.get()
                                                  options:options
                                                    error:&error])
            LOG("Speech: could not restore the audio session: ",
                Strings::toStdString(error));
    };
}
} // namespace

std::optional<Error> prepareAudioSession(AudioSessionPolicy policy,
                                         Callback& restore)
{
    restore = [] {};

    auto* session = [AVAudioSession sharedInstance];
    auto* category = session.category;

    if (canRecord(category))
        return std::nullopt;

    if (policy == AudioSessionPolicy::leaveAlone)
        return Error {ErrorCode::audioSession,
                      "The audio session's category ("
                          + Strings::toStdString(category)
                          + ") cannot record, and the policy is leaveAlone"};

    auto* mode = session.mode;
    auto options = session.categoryOptions;
    NSError* error = nil;

    if (!setRecordingCategory(session, mode, options, &error))
        return sessionError("Could not set the PlayAndRecord category", error);

    auto putBack = restorer(category, mode, options);

    if (![session setActive:YES error:&error])
    {
        putBack();
        return sessionError("Could not activate the audio session", error);
    }

    restore = putBack;
    return std::nullopt;
}
} // namespace eacp::Speech::Detail
