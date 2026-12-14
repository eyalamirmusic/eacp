#include <eacp/Core/Core.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Threads/ThreadUtils.h>
#include <eacp/Core/Threads/Timer.h>
#include <eacp/Speech/Speech.h>
#include <NanoTest/NanoTest.h>

#include <atomic>

// Speech without a microphone or a prompt: the helpers, the Recognizer's
// callback rules over a scripted session standing in for the platform's, and
// what the platform answers here. The suite runs headless and its executable
// carries no Info.plist usage descriptions, so on Apple the recognizer is
// never asked for anything (missingUsageDescription) and everywhere else it
// is unsupported. Recognition itself is checked by hand with SpeechDemo.

using namespace nano;
using namespace eacp;

namespace SpeechTests
{
using Speech::Authorization;
using Speech::ErrorCode;
using Speech::Detail::SessionEvents;

template <typename Ready>
bool pumpUntil(Ready ready)
{
    auto poll = Threads::Timer(
        [&]
        {
            if (ready())
                Threads::stopEventLoop();
        },
        Time::MS {5});

    Threads::runEventLoopFor(Time::MS {2000});
    return ready();
}

void settle()
{
    Threads::runEventLoopFor(Time::MS {50});
}

// What the Recognizer called, in order, and whether all of it was on the
// main thread.
struct Calls
{
    explicit Calls(Speech::Recognizer& recognizer)
    {
        recognizer.onTranscript = [this](const Speech::Transcript& transcript)
        {
            note();
            transcripts.add(transcript);
            order.add("transcript");
        };

        recognizer.onError = [this](const Speech::Error& error)
        {
            note();
            errors.add(error);
            order.add("error");
        };

        recognizer.onEnded = [this]
        {
            note();
            ++ended;
            order.add("ended");
        };
    }

    void note() { allOnMainThread = allOnMainThread && Threads::isMainThread(); }

    bool waitForEnd()
    {
        pumpUntil([this] { return ended > 0; });
        settle();
        return ended == 1 && allOnMainThread;
    }

    Vector<Speech::Transcript> transcripts;
    Vector<Speech::Error> errors;
    Vector<std::string> order;
    int ended = 0;
    bool allOnMainThread = true;
};

// A session the test scripts: what it does when started and stopped, and a
// count of what reached it.
struct Script
{
    std::function<void(SessionEvents&)> onStart = [](SessionEvents&) {};
    std::function<void(SessionEvents&)> onStop = [](SessionEvents&) {};

    SessionEvents events;
    int started = 0;
    int stopped = 0;
    int destroyed = 0;
    std::atomic<int> framesAppended = 0;
};

class ScriptedSession final : public Speech::Detail::Session
{
public:
    explicit ScriptedSession(Script& scriptToUse)
        : script(scriptToUse)
    {
    }

    ~ScriptedSession() override { ++script.destroyed; }

    void stop() override
    {
        ++script.stopped;
        script.onStop(script.events);
    }

    void appendAudio(const Speech::Detail::AudioBlock& block) override
    {
        script.framesAppended += block.numFrames;
    }

private:
    Script& script;
};

Speech::Detail::SessionFactory scripted(Script& script)
{
    return [&script](const Speech::RecognitionOptions&, SessionEvents events)
    {
        ++script.started;
        script.events = std::move(events);
        script.onStart(script.events);
        return OwningPointer<Speech::Detail::Session> {new ScriptedSession(script)};
    };
}

Speech::Transcript said(std::string text, bool isFinal)
{
    auto transcript = Speech::Transcript {};
    transcript.text = std::move(text);
    transcript.isFinal = isFinal;
    return transcript;
}

auto tCombine = test("Speech/combineKeepsTheMoreRestrictive") = []
{
    using Speech::Detail::combine;

    check(combine(Authorization::authorized, Authorization::authorized)
          == Authorization::authorized);
    check(combine(Authorization::authorized, Authorization::notDetermined)
          == Authorization::notDetermined);
    check(combine(Authorization::denied, Authorization::notDetermined)
          == Authorization::denied);
    check(combine(Authorization::denied, Authorization::restricted)
          == Authorization::restricted);
    check(combine(Authorization::unsupported, Authorization::authorized)
          == Authorization::unsupported);
    check(combine(Authorization::authorized, Authorization::unsupported)
          == Authorization::unsupported);
};

auto tLanguageTag = test("Speech/localesBecomeLanguageTags") = []
{
    using Speech::Detail::toLanguageTag;

    check(toLanguageTag("en_US") == "en-US");
    check(toLanguageTag("en-US") == "en-US");
    check(toLanguageTag("zh_Hans_CN") == "zh-Hans-CN");
    check(toLanguageTag("").empty());
};

auto tUsableBlocks = test("Speech/onlyRealAudioBlocksAreUsable") = []
{
    using Speech::Detail::AudioBlock;
    using Speech::Detail::isUsable;

    float samples[8] = {};

    check(isUsable(AudioBlock {samples, 8, 1, 48000.0}));
    check(isUsable(AudioBlock {samples, 4, 2, 44100.0}));
    check(!isUsable(AudioBlock {nullptr, 8, 1, 48000.0}));
    check(!isUsable(AudioBlock {samples, 0, 1, 48000.0}));
    check(!isUsable(AudioBlock {samples, 8, 0, 48000.0}));
    check(!isUsable(AudioBlock {samples, 8, 1, 0.0}));
    check(!isUsable(AudioBlock {samples, 8, 1, -1.0}));
};

auto tLaterTurn = test("Speech/transcriptsThenOneEndOnALaterTurn") = []
{
    auto script = Script {};
    script.onStart = [](SessionEvents& events)
    {
        events.transcript(said("hello", false));
        events.transcript(said("hello world", true));
        events.finished(std::nullopt);
    };

    auto recognizer = Speech::Recognizer {scripted(script)};
    auto calls = Calls {recognizer};

    check(recognizer.start());
    check(recognizer.isRunning());
    check(calls.order.empty());

    check(calls.waitForEnd());
    check(!recognizer.isRunning());
    check(calls.order == Vector<std::string> {"transcript", "transcript", "ended"});
    check(calls.transcripts[0].text == "hello");
    check(!calls.transcripts[0].isFinal);
    check(calls.transcripts[1].text == "hello world");
    check(calls.transcripts[1].isFinal);
    check(script.destroyed == 1);
};

auto tBusy = test("Speech/startWhileRunningIsRefused") = []
{
    auto script = Script {};
    auto recognizer = Speech::Recognizer {scripted(script)};
    auto calls = Calls {recognizer};

    check(recognizer.start());
    check(!recognizer.start());
    check(script.started == 1);

    settle();
    check(calls.order.empty());
    check(recognizer.isRunning());
};

auto tErrorThenEnd = test("Speech/anErrorComesOnceBeforeTheEnd") = []
{
    auto script = Script {};
    script.onStart = [](SessionEvents& events)
    { events.finished(Speech::Error {ErrorCode::noSpeech, "silence"}); };

    auto recognizer = Speech::Recognizer {scripted(script)};
    auto calls = Calls {recognizer};
    recognizer.start();

    check(calls.waitForEnd());
    check(calls.order == Vector<std::string> {"error", "ended"});
    check(calls.errors[0].code == ErrorCode::noSpeech);
    check(calls.errors[0].message == "silence");
};

auto tStop = test("Speech/stopLetsTheFinalTranscriptArrive") = []
{
    auto script = Script {};
    script.onStart = [](SessionEvents& events)
    { events.transcript(said("make it", false)); };
    script.onStop = [](SessionEvents& events)
    {
        events.transcript(said("make it louder", true));
        events.finished(std::nullopt);
    };

    auto recognizer = Speech::Recognizer {scripted(script)};
    auto calls = Calls {recognizer};
    recognizer.start();

    pumpUntil([&] { return !calls.transcripts.empty(); });
    check(calls.ended == 0);

    recognizer.stop();
    check(script.stopped == 1);
    check(calls.waitForEnd());
    check(calls.transcripts.size() == 2);
    check(calls.transcripts[1].text == "make it louder");
    check(calls.transcripts[1].isFinal);
};

auto tCancel = test("Speech/cancelEndsAtOnceWithNothingMore") = []
{
    auto script = Script {};
    script.onStart = [](SessionEvents& events)
    {
        events.transcript(said("never seen", false));
        events.finished(std::nullopt);
    };

    auto recognizer = Speech::Recognizer {scripted(script)};
    auto calls = Calls {recognizer};
    recognizer.start();
    recognizer.cancel();

    check(!recognizer.isRunning());
    check(script.destroyed == 1);

    settle();
    check(calls.order.empty());
};

auto tCancelThenStart = test("Speech/aNewSessionIgnoresTheCancelledOnesEvents") = []
{
    auto script = Script {};
    auto recognizer = Speech::Recognizer {scripted(script)};
    auto calls = Calls {recognizer};

    recognizer.start();
    auto firstEvents = script.events;
    recognizer.cancel();

    check(recognizer.start());
    firstEvents.transcript(said("stale", true));
    firstEvents.finished(std::nullopt);

    settle();
    check(calls.order.empty());
    check(recognizer.isRunning());

    script.events.finished(std::nullopt);
    check(calls.waitForEnd());
    check(calls.order == Vector<std::string> {"ended"});
};

auto tAfterFinished = test("Speech/nothingComesAfterTheEnd") = []
{
    auto script = Script {};
    script.onStart = [](SessionEvents& events)
    {
        events.finished(std::nullopt);
        events.transcript(said("late", true));
        events.finished(Speech::Error {});
    };

    auto recognizer = Speech::Recognizer {scripted(script)};
    auto calls = Calls {recognizer};
    recognizer.start();

    check(calls.waitForEnd());
    check(calls.order == Vector<std::string> {"ended"});
};

auto tDestroyed = test("Speech/aDestroyedRecognizerHearsNothing") = []
{
    auto script = Script {};
    auto ended = 0;

    {
        auto recognizer = Speech::Recognizer {scripted(script)};
        recognizer.onEnded = [&ended] { ++ended; };
        recognizer.start();
    }

    check(script.destroyed == 1);
    script.events.transcript(said("gone", true));
    script.events.finished(std::nullopt);

    settle();
    check(ended == 0);
};

auto tFromWorker = test("Speech/eventsFromAWorkerArriveOnTheMainThread") = []
{
    if (!Platform::hasThreads())
        return;

    auto script = Script {};
    auto recognizer = Speech::Recognizer {scripted(script)};
    auto calls = Calls {recognizer};
    recognizer.start();

    auto events = script.events;

    Threads::Thread(
        [events]
        {
            events.transcript(said("from a worker", true));
            events.finished(std::nullopt);
        })
        .join();

    check(calls.order.empty());
    check(calls.waitForEnd());
    check(calls.order == Vector<std::string> {"transcript", "ended"});
};

auto tAppendAudio = test("Speech/appendAudioReachesTheRunningSessionOnly") = []
{
    auto script = Script {};
    auto recognizer = Speech::Recognizer {scripted(script)};
    float samples[64] = {};

    recognizer.appendAudio(samples, 64, 1, 16000.0);
    check(script.framesAppended == 0);

    recognizer.start();
    recognizer.appendAudio(samples, 64, 1, 16000.0);
    recognizer.appendAudio(samples, 32, 2, 16000.0);
    recognizer.appendAudio(samples, 64, 1, 0.0);
    recognizer.appendAudio(nullptr, 64, 1, 16000.0);
    check(script.framesAppended == 96);

    if (Platform::hasThreads())
    {
        Threads::Thread([&] { recognizer.appendAudio(samples, 16, 1, 16000.0); })
            .join();
        check(script.framesAppended == 112);
    }

    auto beforeCancel = script.framesAppended.load();
    recognizer.cancel();
    recognizer.appendAudio(samples, 64, 1, 16000.0);
    check(script.framesAppended == beforeCancel);
};

auto tPlatformAnswers = test("Speech/withoutUsageDescriptionsNothingIsAsked") = []
{
    if (!Platform::isApple())
    {
        check(!Speech::isSupported());
        check(!Speech::isSupported(Speech::AudioInput::appProvided));
        check(Speech::supportedLocales().empty());
    }

    if (Speech::isSupported(Speech::AudioInput::appProvided))
        return;

    check(!Speech::isSupported());
    check(!Speech::isAvailable());
    check(!Speech::isAvailable("en-US", true));
    check(Speech::authorizationStatus() == Authorization::unsupported);
    check(Speech::authorizationStatus(Speech::AudioInput::appProvided)
          == Authorization::unsupported);
};

auto tLocaleTags = test("Speech/supportedLocalesAreSortedLanguageTags") = []
{
    auto locales = Speech::supportedLocales();

    for (auto& locale: locales)
        check(locale.find('_') == std::string::npos);

    check(std::is_sorted(locales.begin(), locales.end()));
};

auto tNativeSession = test("Speech/aNativeSessionEndsWithTheReason") = []
{
    if (Speech::isSupported(Speech::AudioInput::appProvided))
        return;

    auto recognizer = Speech::Recognizer {};
    auto calls = Calls {recognizer};

    auto options = Speech::RecognitionOptions {};
    options.input = Speech::AudioInput::appProvided;
    check(recognizer.start(options));
    check(calls.order.empty());

    check(calls.waitForEnd());
    check(calls.order == Vector<std::string> {"error", "ended"});
    check(calls.errors[0].code
          == (Platform::isApple() ? ErrorCode::missingUsageDescription
                                  : ErrorCode::unsupported));
};

auto tAuthorization = test("Speech/requestAuthorizationAnswersOnceLater") = []
{
    auto answers = Vector<Authorization> {};
    auto onMain = true;

    Speech::requestAuthorization(Speech::AudioInput::microphone,
                                 [&](Authorization status)
                                 {
                                     onMain = onMain && Threads::isMainThread();
                                     answers.add(status);
                                 });

    check(answers.empty());
    pumpUntil([&] { return !answers.empty(); });
    settle();

    check(answers.size() == 1);
    check(onMain);
    check(answers[0] == Speech::authorizationStatus());
};
} // namespace SpeechTests
