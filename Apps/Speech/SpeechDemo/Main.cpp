#include <eacp/Speech/Speech.h>
#include <eacp/UI/UI.h>

#include <Gallery/Demo.h>

// Speech::Recognizer by hand: press Speak, say something, and the transcript
// fills the text field as you talk; press Stop (or pause) for the final one.
// The first press asks for speech recognition and the microphone. On device
// only keeps the audio off Apple's servers, where the locale has a model.

namespace SpeechDemoDemo
{
using namespace eacp;

namespace
{
std::string describe(Speech::ErrorCode code)
{
    switch (code)
    {
        case Speech::ErrorCode::unsupported:
            return "no speech recognition on this platform";
        case Speech::ErrorCode::missingUsageDescription:
            return "the Info.plist lacks a usage description";
        case Speech::ErrorCode::notAuthorized:
            return "not authorized";
        case Speech::ErrorCode::localeUnsupported:
            return "this locale is not supported";
        case Speech::ErrorCode::onDeviceUnavailable:
            return "no on-device model for this locale";
        case Speech::ErrorCode::recognizerUnavailable:
            return "the recognizer is unavailable right now";
        case Speech::ErrorCode::audioSession:
            return "the audio session could not record";
        case Speech::ErrorCode::audioInput:
            return "the microphone could not be opened";
        case Speech::ErrorCode::noSpeech:
            return "nothing was heard";
        case Speech::ErrorCode::recognitionFailed:
            return "recognition failed";
    }

    return {};
}

std::string initialStatus()
{
    if (!Speech::isSupported())
        return "Speech recognition is not supported here";

    return Speech::isAvailable() ? "Press Speak and say something"
                                 : "No recognizer for your locale right now";
}

struct Content final : UI::Component
{
    Content()
    {
        speak.onClick = [this] { toggle(); };
        addAndMakeVisible(speak);

        onDevice.setChecked(false);
        addAndMakeVisible(onDevice);

        transcript.setPlaceholder("Your words appear here");
        addAndMakeVisible(transcript);

        status.setFontSize(13.f);
        addAndMakeVisible(status);

        recognizer.onTranscript = [this](const Speech::Transcript& heard)
        {
            transcript.setText(heard.text);

            if (heard.isFinal && heard.confidence)
                status.setText(
                    Strings::format("Final, confidence {:.2f}", *heard.confidence));
        };

        recognizer.onError = [this](const Speech::Error& error)
        { status.setText("Stopped: " + describe(error.code)); };

        recognizer.onEnded = [this] { speak.setText("Speak"); };
    }

    void paint(UI::Graphics& g) override
    {
        g.fillAll(getHostTheme().get(UI::ThemeKeys::background));
    }

    void resized() override
    {
        auto area = getLocalBounds().inset(24.f);
        auto row = area.removeFromTop(36.f);

        speak.setBounds(row.removeFromLeft(120.f));
        row.removeFromLeft(16.f);
        onDevice.setBounds(row);

        area.removeFromTop(16.f);
        transcript.setBounds(area.removeFromTop(36.f));
        area.removeFromTop(12.f);
        status.setBounds(area.removeFromTop(24.f));
    }

private:
    void toggle()
    {
        if (recognizer.isRunning())
        {
            recognizer.stop();
            status.setText("Finishing...");
            return;
        }

        // Unauthorized, the session ends at once with notAuthorized, which
        // the status line then says.
        Speech::requestAuthorization(Speech::AudioInput::microphone,
                                     [this](Speech::Authorization) { start(); });
    }

    void start()
    {
        auto options = Speech::RecognitionOptions {};
        options.requireOnDevice = onDevice.isChecked();
        options.addPunctuation = true;

        if (recognizer.start(options))
        {
            speak.setText("Stop");
            status.setText("Listening...");
        }
    }

    Speech::Recognizer recognizer;
    UI::Button speak {"Speak"};
    UI::Checkbox onDevice {"On device only"};
    UI::TextEditor transcript;
    UI::Label status {initialStatus()};
};

Graphics::WindowOptions makeOptions()
{
    return {.title = "Speech Demo", .width = 640, .height = 240};
}

struct App
{
    UI::HostFor<Content> host {{.fontPointSize = 13.f}};
    Graphics::Window window {host, makeOptions()};
};
} // namespace
} // namespace SpeechDemoDemo

EACP_DEMO(SpeechDemo)
{
    return eacp::Apps::run<App>();
}
