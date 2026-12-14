#pragma once

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Common.h>

#include <memory>

// Speech to text: the words someone says into the microphone, or into audio the
// app hands over, as partial transcripts while they speak and a final one when
// they stop.
//
// Apple's Speech framework (SFSpeechRecognizer) on iOS and macOS. Everywhere
// else the same calls exist and answer `unsupported` through the same
// callbacks, so no symbol is missing.
//
// Every callback runs on the main thread, on a later turn of the event loop:
// never from inside the call that caused it.
namespace eacp::Speech
{
enum class Authorization
{
    authorized,

    // The user refused speech recognition or the microphone, now or earlier
    // (Settings, then Privacy & Security, turns it back on).
    denied,

    // A device policy forbids it; the user cannot grant it either.
    restricted,

    // Never asked: requestAuthorization asks.
    notDetermined,

    // No recognizer on this platform, or the app's Info.plist lacks a usage
    // description it needs (see isSupported).
    unsupported
};

enum class AudioInput
{
    // Recognizer opens the microphone itself (AVAudioEngine's input).
    microphone,

    // The app hands blocks over with Recognizer::appendAudio, from whatever it
    // already records with. The microphone is neither opened nor asked for,
    // and the audio session is left alone.
    appProvided
};

// What Recognizer does to iOS's AVAudioSession, which the whole app shares and
// which an app playing sound through its own engine already owns. macOS has no
// audio session, and AudioInput::appProvided never touches it.
enum class AudioSessionPolicy
{
    // Recording needs the PlayAndRecord or Record category. When the session
    // is already in one, nothing changes. Otherwise (Playback, Ambient,
    // SoloAmbient) its category becomes PlayAndRecord, keeping its mode and
    // options and adding DefaultToSpeaker so playback stays on the speaker,
    // and it is activated; when the session ends the previous category, mode
    // and options are put back. The session is never deactivated, so an
    // engine the app runs keeps running, but changing the category is a route
    // change that engine sees.
    configureIfNeeded,

    // Never touched. If its category cannot record, the session ends with
    // ErrorCode::audioSession: the app configures the session itself.
    leaveAlone
};

struct RecognitionOptions
{
    // A BCP 47 tag such as "en-US" ("en_US" works too). Empty means the user's
    // current locale.
    std::string locale;

    // Recognize on the device only, never on a server. If this locale has no
    // on-device model, the session ends with ErrorCode::onDeviceUnavailable.
    bool requireOnDevice = false;

    // Transcripts while the user speaks (isFinal false), not only the last.
    bool reportPartialResults = true;

    // Punctuation in the transcript, where the platform can (iOS 16, macOS 13).
    bool addPunctuation = false;

    AudioInput input = AudioInput::microphone;
    AudioSessionPolicy audioSession = AudioSessionPolicy::configureIfNeeded;
};

struct Transcript
{
    // Everything heard so far in this session, not only the latest words.
    std::string text;

    // The last transcript of the session; nothing else follows but onEnded.
    bool isFinal = false;

    // 0 to 1, where the platform reports it: on Apple, final transcripts only.
    std::optional<float> confidence;
};

enum class ErrorCode
{
    // No recognizer on this platform.
    unsupported,

    // The Info.plist lacks NSSpeechRecognitionUsageDescription, or
    // NSMicrophoneUsageDescription for AudioInput::microphone. The system
    // would end the app at the first request, so eacp does not make one.
    missingUsageDescription,

    // authorizationStatus() is not `authorized`: call requestAuthorization
    // first.
    notAuthorized,

    // No recognizer for RecognitionOptions::locale.
    localeUnsupported,

    // requireOnDevice, and this locale has no on-device model.
    onDeviceUnavailable,

    // The recognizer exists but cannot run now (often: no network for a
    // server-backed locale).
    recognizerUnavailable,

    // The audio session could not be configured, or its category cannot
    // record under AudioSessionPolicy::leaveAlone.
    audioSession,

    // The microphone could not be opened or delivered no audio.
    audioInput,

    // The session ran, but nobody said anything it could recognize.
    noSpeech,

    // Anything else the recognizer reported.
    recognitionFailed
};

struct Error
{
    ErrorCode code = ErrorCode::recognitionFailed;
    std::string message;
};

using AuthorizationCallback = std::function<void(Authorization status)>;

// Whether this platform has a recognizer and the app carries what it needs to
// use it with `input`: on iOS and macOS, NSSpeechRecognitionUsageDescription
// in the Info.plist, and NSMicrophoneUsageDescription too for the microphone.
// Add them with eacp_add_plist_entries (or PLIST on a demo).
bool isSupported(AudioInput input = AudioInput::microphone);

// Whether a recognizer for `locale` (empty: the user's) can run now, and on
// the device alone if `onDevice`. False wherever isSupported(appProvided) is.
// Asks nobody for anything and needs no authorization.
bool isAvailable(const std::string& locale = {}, bool onDevice = false);

// The locales the platform can recognize, as BCP 47 tags ("en-US"), sorted.
// Empty where there is no recognizer.
Vector<std::string> supportedLocales();

// Speech recognition's authorization combined with the microphone's (for
// AudioInput::microphone): the more restrictive of the two.
Authorization authorizationStatus(AudioInput input = AudioInput::microphone);

// Asks the user for whatever authorizationStatus(input) still lacks: speech
// recognition, then the microphone. Answers once with the new status. Asks
// nothing, and answers the current status, where it is already decided,
// unsupported, or the app is headless. May be called from any thread.
void requestAuthorization(
    AudioInput input = AudioInput::microphone,
    AuthorizationCallback onResult = [](Authorization) {});

namespace Detail
{
// One block of app-provided audio, float samples, interleaved when there is
// more than one channel.
struct AudioBlock
{
    const float* samples = nullptr;
    int numFrames = 0;
    int numChannels = 1;
    double sampleRate = 0.0;
};

// What a running backend session reports, from any thread. `finished` is the
// end of the session, called once, with the error that ended it if any.
struct SessionEvents
{
    std::function<void(Transcript)> transcript = [](Transcript) {};
    std::function<void(std::optional<Error>)> finished = [](std::optional<Error>) {};
};

// A backend's running session. stop() ends the audio and lets the final
// transcript and `finished` arrive; destroying it cancels, after which its
// events may still be called but are ignored.
class Session
{
public:
    virtual ~Session() = default;

    virtual void stop() = 0;

    // Called from any thread, serialized with stop() and destruction.
    virtual void appendAudio(const AudioBlock&) {}
};

using SessionFactory = std::function<OwningPointer<Session>(
    const RecognitionOptions& options, SessionEvents events)>;

// The platform's sessions: Apple's Speech framework, or one that finishes at
// once with ErrorCode::unsupported.
SessionFactory nativeSessions();

// The more restrictive of two statuses.
Authorization combine(Authorization first, Authorization second);

// "en_US" and "en-US" alike become "en-US".
std::string toLanguageTag(std::string locale);

// Whether `block` is something appendAudio can pass on.
bool isUsable(const AudioBlock& block);
} // namespace Detail

// One recognition session at a time, from start() to onEnded. Use it from the
// main thread; appendAudio alone may come from any thread.
//
// The rules every platform keeps:
// - start() answers on a later turn: zero or more onTranscript calls, the last
//   one isFinal where the platform reached a final transcript, then at most
//   one onError, then exactly one onEnded.
// - stop() ends the audio; the final transcript and onEnded follow.
// - cancel() ends it at once: nothing more is called for that session, not
//   even onEnded.
// - Destroying the Recognizer cancels.
class Recognizer
{
public:
    Recognizer();

    // A Recognizer backed by `factory` in place of the platform's: for tests.
    explicit Recognizer(Detail::SessionFactory factory);

    ~Recognizer();

    Recognizer(const Recognizer&) = delete;
    Recognizer& operator=(const Recognizer&) = delete;

    std::function<void(const Transcript&)> onTranscript = [](const Transcript&) {};
    std::function<void(const Error&)> onError = [](const Error&) {};
    std::function<void()> onEnded = [] {};

    // Starts a session. False, with nothing called, while one is running
    // (isRunning()); true otherwise, and onEnded follows unless cancelled.
    // Authorization is not asked for here: a session started without it ends
    // with ErrorCode::notAuthorized.
    bool start(const RecognitionOptions& options = {});

    void stop();
    void cancel();

    // True from start() until onEnded is called or cancel().
    bool isRunning() const;

    // Audio for a session started with AudioInput::appProvided: `numFrames`
    // frames of `numChannels` interleaved float samples at `sampleRate`.
    // Copied before it returns. May be called from any thread, but it takes a
    // lock and allocates, so a realtime audio callback should hand blocks to
    // another thread first. Ignored when no such session is running.
    void appendAudio(const float* samples,
                     int numFrames,
                     int numChannels,
                     double sampleRate);

private:
    struct Shared;

    void finish(std::optional<Error> error);
    void endSession();

    Detail::SessionFactory factory;
    std::shared_ptr<Shared> shared;
    bool running = false;

    Threads::Mutex sessionLock;
    OwningPointer<Detail::Session> session;
};
} // namespace eacp::Speech
