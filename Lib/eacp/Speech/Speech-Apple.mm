#import <AVFoundation/AVFoundation.h>
#import <Speech/Speech.h>

#include "Speech-Apple.h"

#include <eacp/Core/ObjC/AutoReleasePool.h>
#include <eacp/Core/ObjC/ObjC.h>
#include <eacp/Core/ObjC/Strings.h>

#include <algorithm>
#include <atomic>

// Apple's Speech framework, the same on iOS and macOS: an SFSpeechRecognizer
// for the locale, fed through an SFSpeechAudioBufferRecognitionRequest from an
// AVAudioEngine input tap, or from Recognizer::appendAudio. Its results arrive
// on the main queue. Nothing here asks the user for anything, or opens the
// microphone, without both usage descriptions in the Info.plist: the system
// ends an app that does.

namespace eacp::Speech
{
namespace
{
constexpr auto speechUsageKey = "NSSpeechRecognitionUsageDescription";
constexpr auto microphoneUsageKey = "NSMicrophoneUsageDescription";

bool hasUsageDescription(const char* key)
{
    id reason = [NSBundle.mainBundle
        objectForInfoDictionaryKey:Strings::toNSString(key)];

    return [reason isKindOfClass:[NSString class]]
           && ((NSString*) reason).length > 0;
}

bool hasUsageDescriptions(AudioInput input)
{
    return hasUsageDescription(speechUsageKey)
           && (input == AudioInput::appProvided
               || hasUsageDescription(microphoneUsageKey));
}

Authorization fromSpeech(SFSpeechRecognizerAuthorizationStatus status)
{
    switch (status)
    {
        case SFSpeechRecognizerAuthorizationStatusAuthorized:
            return Authorization::authorized;
        case SFSpeechRecognizerAuthorizationStatusDenied:
            return Authorization::denied;
        case SFSpeechRecognizerAuthorizationStatusRestricted:
            return Authorization::restricted;
        case SFSpeechRecognizerAuthorizationStatusNotDetermined:
            return Authorization::notDetermined;
    }

    return Authorization::notDetermined;
}

Authorization fromCapture(AVAuthorizationStatus status)
{
    switch (status)
    {
        case AVAuthorizationStatusAuthorized:
            return Authorization::authorized;
        case AVAuthorizationStatusDenied:
            return Authorization::denied;
        case AVAuthorizationStatusRestricted:
            return Authorization::restricted;
        case AVAuthorizationStatusNotDetermined:
            return Authorization::notDetermined;
    }

    return Authorization::notDetermined;
}

Authorization speechStatus()
{
    if (!hasUsageDescription(speechUsageKey))
        return Authorization::unsupported;

    return fromSpeech([SFSpeechRecognizer authorizationStatus]);
}

Authorization microphoneStatus()
{
    if (!hasUsageDescription(microphoneUsageKey))
        return Authorization::unsupported;

    return fromCapture(
        [AVCaptureDevice authorizationStatusForMediaType:AVMediaTypeAudio]);
}

std::string describe(Authorization status)
{
    switch (status)
    {
        case Authorization::authorized:
            return "authorized";
        case Authorization::denied:
            return "denied";
        case Authorization::restricted:
            return "restricted";
        case Authorization::notDetermined:
            return "not determined";
        case Authorization::unsupported:
            return "unsupported";
    }

    return {};
}

ObjC::Ptr<SFSpeechRecognizer> makeRecognizer(const std::string& locale)
{
    if (locale.empty())
        return {[[SFSpeechRecognizer alloc] init]};

    auto* identifier = Strings::toNSString(Detail::toLanguageTag(locale));
    auto* nsLocale = [NSLocale localeWithLocaleIdentifier:identifier];
    return {[[SFSpeechRecognizer alloc] initWithLocale:nsLocale]};
}

std::optional<float> confidenceOf(SFTranscription* transcription)
{
    auto* segments = transcription.segments;

    if (segments.count == 0)
        return std::nullopt;

    auto total = 0.f;

    for (SFTranscriptionSegment* segment in segments)
        total += segment.confidence;

    if (total <= 0.f)
        return std::nullopt;

    return total / (float) segments.count;
}

Error errorFrom(NSError* error)
{
    auto message = Strings::toStdString(error);
    auto domain = Strings::toStdString(error.domain);

    if (domain == "kAFAssistantErrorDomain" && error.code == 1110)
        return {ErrorCode::noSpeech, message};

    return {ErrorCode::recognitionFailed, message};
}

// What the result handler and the session share, alive until both let go.
struct SessionCore
{
    ObjC::Ptr<SFSpeechRecognizer> recognizer;
    ObjC::Ptr<SFSpeechAudioBufferRecognitionRequest> request;
    ObjC::Ptr<SFSpeechRecognitionTask> task;
    ObjC::Ptr<AVAudioEngine> engine;
    Callback restoreAudioSession = [] {};
    Detail::SessionEvents events;
    std::atomic<bool> done = false;

    void endAudio()
    {
        if (engine)
        {
            [engine.get() stop];
            [engine.get().inputNode removeTapOnBus:0];
            engine.release();
        }

        [request.get() endAudio];

        restoreAudioSession();
        restoreAudioSession = [] {};
    }

    void finish(std::optional<Error> error)
    {
        if (done.exchange(true))
            return;

        endAudio();
        events.finished(std::move(error));
    }

    void handle(SFSpeechRecognitionResult* result, NSError* error)
    {
        if (done)
            return;

        if (result != nil)
        {
            auto* best = result.bestTranscription;
            auto transcript = Transcript {};
            transcript.text = Strings::toStdString(best.formattedString);
            transcript.isFinal = result.isFinal;

            if (result.isFinal)
                transcript.confidence = confidenceOf(best);

            events.transcript(transcript);

            if (result.isFinal)
            {
                finish(std::nullopt);
                return;
            }
        }

        if (error != nil)
            finish(errorFrom(error));
    }
};

std::optional<Error> openMicrophone(SessionCore& core,
                                    const RecognitionOptions& options)
{
    auto restore = Callback {[] {}};

    if (auto error = Detail::prepareAudioSession(options.audioSession, restore))
        return error;

    core.restoreAudioSession = restore;
    core.engine = ObjC::makePtr<AVAudioEngine>();

    auto* input = core.engine.get().inputNode;
    auto* format = [input outputFormatForBus:0];

    if (format.channelCount == 0 || format.sampleRate <= 0.0)
        return Error {ErrorCode::audioInput, "No microphone input is available"};

    auto* request = core.request.get();

    [input installTapOnBus:0
                bufferSize:1024
                    format:format
                     block:^(AVAudioPCMBuffer* buffer, AVAudioTime*) {
                       [request appendAudioPCMBuffer:buffer];
                     }];

    [core.engine.get() prepare];

    NSError* error = nil;

    if (![core.engine.get() startAndReturnError:&error])
        return Error {ErrorCode::audioInput,
                      "Could not start the microphone: "
                          + Strings::toStdString(error)};

    return std::nullopt;
}

// Mono, whatever came in: the recognizer wants one voice, not a layout.
ObjC::Ptr<AVAudioPCMBuffer> monoBufferFor(const Detail::AudioBlock& block)
{
    auto format = ObjC::Ptr<AVAudioFormat> {
        [[AVAudioFormat alloc] initStandardFormatWithSampleRate:block.sampleRate
                                                       channels:1]};

    if (!format)
        return {};

    auto buffer = ObjC::Ptr<AVAudioPCMBuffer> {[[AVAudioPCMBuffer alloc]
        initWithPCMFormat:format.get()
            frameCapacity:(AVAudioFrameCount) block.numFrames]};

    if (!buffer)
        return {};

    buffer.get().frameLength = (AVAudioFrameCount) block.numFrames;
    auto* out = buffer.get().floatChannelData[0];
    auto scale = 1.f / (float) block.numChannels;

    for (auto frame = 0; frame < block.numFrames; ++frame)
    {
        auto* in = block.samples + frame * block.numChannels;
        auto sum = 0.f;

        for (auto channel = 0; channel < block.numChannels; ++channel)
            sum += in[channel];

        out[frame] = sum * scale;
    }

    return buffer;
}

class AppleSession final : public Detail::Session
{
public:
    AppleSession(std::shared_ptr<SessionCore> coreToUse, AudioInput inputToUse)
        : core(std::move(coreToUse))
        , input(inputToUse)
    {
    }

    ~AppleSession() override
    {
        core->done = true;
        [core->task.get() cancel];
        core->task.release();
        core->endAudio();
    }

    void stop() override
    {
        if (!core->done)
            core->endAudio();
    }

    void appendAudio(const Detail::AudioBlock& block) override
    {
        if (input != AudioInput::appProvided || core->done)
            return;

        auto pool = ObjC::AutoReleasePool {};

        if (auto buffer = monoBufferFor(block))
            [core->request.get() appendAudioPCMBuffer:buffer.get()];
    }

private:
    std::shared_ptr<SessionCore> core;
    AudioInput input;
};

std::optional<Error> preflight(const RecognitionOptions& options)
{
    if (!hasUsageDescriptions(options.input))
        return Error {ErrorCode::missingUsageDescription,
                      options.input == AudioInput::microphone
                          ? "The Info.plist needs NSSpeechRecognitionUsageDescription "
                            "and NSMicrophoneUsageDescription"
                          : "The Info.plist needs NSSpeechRecognitionUsageDescription"};

    auto status = authorizationStatus(options.input);

    if (status != Authorization::authorized)
        return Error {ErrorCode::notAuthorized,
                      "Speech recognition is " + describe(status)
                          + ": call requestAuthorization first"};

    return std::nullopt;
}

std::optional<Error> prepareRecognizer(SessionCore& core,
                                       const RecognitionOptions& options)
{
    core.recognizer = makeRecognizer(options.locale);

    if (!core.recognizer)
        return Error {ErrorCode::localeUnsupported,
                      "No recognizer for the locale '" + options.locale + "'"};

    auto* recognizer = core.recognizer.get();

    if (options.requireOnDevice && !recognizer.supportsOnDeviceRecognition)
        return Error {ErrorCode::onDeviceUnavailable,
                      "No on-device recognition for this locale"};

    if (!recognizer.isAvailable)
        return Error {ErrorCode::recognizerUnavailable,
                      "The recognizer is not available right now"};

    recognizer.queue = NSOperationQueue.mainQueue;

    auto* request = [[SFSpeechAudioBufferRecognitionRequest alloc] init];
    core.request = request;
    request.shouldReportPartialResults = options.reportPartialResults;
    request.requiresOnDeviceRecognition = options.requireOnDevice;

    if (@available(macOS 13.0, iOS 16.0, *))
        request.addsPunctuation = options.addPunctuation;

    return std::nullopt;
}

OwningPointer<Detail::Session> startSession(const RecognitionOptions& options,
                                            Detail::SessionEvents events)
{
    auto core = std::make_shared<SessionCore>();
    core->events = std::move(events);

    auto fail = [&core](Error error)
    {
        core->finish(std::move(error));
        return OwningPointer<Detail::Session> {};
    };

    if (auto error = preflight(options))
        return fail(*error);

    if (auto error = prepareRecognizer(*core, options))
        return fail(*error);

    if (options.input == AudioInput::microphone)
    {
        if (auto error = openMicrophone(*core, options))
            return fail(*error);
    }

    auto handler = ^(SFSpeechRecognitionResult* result, NSError* error) {
      core->handle(result, error);
    };

    core->task = ObjC::attachPtr(
        [core->recognizer.get() recognitionTaskWithRequest:core->request.get()
                                             resultHandler:handler]);

    return OwningPointer<Detail::Session> {new AppleSession(core, options.input)};
}
} // namespace

bool isSupported(AudioInput input)
{
    return hasUsageDescriptions(input);
}

bool isAvailable(const std::string& locale, bool onDevice)
{
    if (!hasUsageDescription(speechUsageKey))
        return false;

    auto recognizer = makeRecognizer(locale);

    return recognizer && recognizer.get().isAvailable
           && (!onDevice || recognizer.get().supportsOnDeviceRecognition);
}

Vector<std::string> supportedLocales()
{
    auto locales = Vector<std::string> {};

    for (NSLocale* locale in [SFSpeechRecognizer supportedLocales])
        locales.add(Detail::toLanguageTag(
            Strings::toStdString(locale.localeIdentifier)));

    std::sort(locales.begin(), locales.end());
    return locales;
}

Authorization authorizationStatus(AudioInput input)
{
    auto speech = speechStatus();

    if (input == AudioInput::appProvided)
        return speech;

    return Detail::combine(speech, microphoneStatus());
}

void Detail::requestAuthorizationNative(AudioInput input,
                                        AuthorizationCallback onResult)
{
    if (authorizationStatus(input) != Authorization::notDetermined)
    {
        onResult(authorizationStatus(input));
        return;
    }

    auto askMicrophone = [input, onResult]
    {
        auto needsMicrophone = input == AudioInput::microphone
                               && microphoneStatus() == Authorization::notDetermined
                               && speechStatus() == Authorization::authorized;

        if (!needsMicrophone)
        {
            onResult(authorizationStatus(input));
            return;
        }

        [AVCaptureDevice requestAccessForMediaType:AVMediaTypeAudio
                                 completionHandler:^(BOOL) {
                                   onResult(authorizationStatus(input));
                                 }];
    };

    if (speechStatus() != Authorization::notDetermined)
    {
        askMicrophone();
        return;
    }

    [SFSpeechRecognizer
        requestAuthorization:^(SFSpeechRecognizerAuthorizationStatus) {
          askMicrophone();
        }];
}

Detail::SessionFactory Detail::nativeSessions()
{
    return startSession;
}
} // namespace eacp::Speech
