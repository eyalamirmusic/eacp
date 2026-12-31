#include "RemoteViewPattern.h"

#include <eacp/Core/Threads/Timer.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/GPU/Sharing/SharedTextureLink.h>
#include <eacp/Network/IPC/Messenger.h>
#include <eacp/UI/Remote/RemoteViewClient.h>
#include <eacp/UI/Remote/RemoteViewMessages.h>
#include <eacp/UI/UI.h>

#include <cstdlib>
#include <string>

// The drawing process of RemoteViewTests: RemoteViewHarness <mode> <signal>,
// where the test creates the file <signal> to move it on.
//
//   pattern    draws the pattern, and its second colour from the signal on
//   slow       pattern, but a layout of the larger size waits for the signal
//   crash      pattern until the signal, then dies without cleaning up
//   animate    a continuous GPUComponent
//   input      a button and two fields that write what reaches them, one event a
//              line, to <signal>
//   malformed  speaks the protocol by hand, badly, then draws one valid frame
//   version    greets with a protocol version nobody has
using namespace eacp;
namespace Pattern = RemoteViewPattern;
namespace Protocol = UI::RemoteViewProtocol;

namespace
{
constexpr auto signalPoll = Time::MS {10};
constexpr auto longestWait = Time::MS {30000};

std::string mode()
{
    return Apps::getAppEnvironment().commandLineArgs[1];
}

bool isSignalled()
{
    return Files::exists(FilePath {Apps::getAppEnvironment().commandLineArgs[2]});
}

struct PatternRoot final : UI::Component
{
    void paint(UI::Graphics& g) override
    {
        g.setColour(signalled ? Pattern::changed : Pattern::initial);
        g.fillRect(getLocalBounds());

        g.setColour(Pattern::corner);
        g.fillRect(Pattern::cornerOf(getLocalBounds()));
    }

    void resized() override
    {
        if (mode() == "slow" && getWidth() > Pattern::smallSide)
            Time::waitUntil(isSignalled, longestWait, signalPoll);
    }

    void checkSignal()
    {
        if (signalled || !isSignalled())
            return;

        if (mode() == "crash")
            std::_Exit(3);

        signalled = true;
        repaint();
    }

    bool signalled = false;
    Threads::Timer poll {[this] { checkSignal(); }, signalPoll};
};

struct AnimatedRoot final : UI::GPUComponent
{
    AnimatedRoot() { setContinuous(true); }

    void render(GPU::Frame& frame) override { frame.beginPass({Pattern::initial}); }
};

void record(const std::string& line)
{
    static auto lines = std::string {};

    lines += line + "\n";
    Files::writeFile(FilePath {Apps::getAppEnvironment().commandLineArgs[2]}, lines);
}

struct InputButton final : UI::Component
{
    InputButton()
    {
        setInterceptsMouseClicks(true);
        setMouseCursor(Graphics::MouseCursor::PointingHand);
    }

    void paint(UI::Graphics& g) override
    {
        g.setColour(pressed ? Pattern::changed : Pattern::initial);
        g.fillRect(getLocalBounds());
    }

    void setPressed(bool isPressed)
    {
        pressed = isPressed;
        repaint();
    }

    static std::string placeOf(const UI::MouseEvent& event)
    {
        return Strings::format(" {} {}", event.position.x, event.position.y);
    }

    void mouseEnter(const UI::MouseEvent&) override { record("enter"); }
    void mouseExit(const UI::MouseEvent&) override { record("exit"); }

    void mouseDown(const UI::MouseEvent& event) override
    {
        const auto isPlain =
            event.button == Graphics::MouseButton::Left && !event.modifiers.shift;

        record((isPlain ? "down" : "special down") + placeOf(event)
               + Strings::format(" x{}", event.clickCount));
        setPressed(true);
    }

    void mouseDrag(const UI::MouseEvent& event) override
    {
        record("drag" + placeOf(event));
    }

    void mouseUp(const UI::MouseEvent& event) override
    {
        record("up" + placeOf(event));
    }

    void mouseDoubleClick(const UI::MouseEvent&) override { record("double"); }

    void mouseCancel(const UI::MouseEvent&) override
    {
        record("cancel");
        setPressed(false);
    }

    bool mouseWheelMove(const UI::MouseEvent& event) override
    {
        record(
            Strings::format("wheel {} {}", event.wheelDelta.x, event.wheelDelta.y));
        return true;
    }

    bool mouseMagnify(const UI::MouseEvent& event) override
    {
        record(Strings::format("magnify {}", event.magnifyScale));
        return true;
    }

    bool pressed = false;
};

// Keeps every key but "z", Escape and Tab.
struct InputField final : UI::Component
{
    explicit InputField(const std::string& nameToUse)
        : name(nameToUse)
    {
        setInterceptsMouseClicks(true);
        setWantsKeyboardFocus(true);
        setMouseCursor(Graphics::MouseCursor::IBeam);
    }

    void focusGained() override { record(name + " focus"); }
    void focusLost() override { record(name + " blur"); }

    bool keep(const std::string& what, const UI::KeyEvent& event) const
    {
        record(name + what + event.characters);

        return event.characters != "z" && event.keyCode != UI::KeyCode::Escape
               && event.keyCode != UI::KeyCode::Tab;
    }

    bool keyDown(const UI::KeyEvent& event) override { return keep(" key ", event); }

    bool keyUp(const UI::KeyEvent& event) override
    {
        return keep(" release ", event);
    }

    bool mouseWheelMove(const UI::MouseEvent&) override
    {
        grabKeyboardFocus();
        return true;
    }

    std::string name;
};

struct InputRoot final : UI::Component
{
    InputRoot() { addChildren({button, first, second}); }

    void resized() override
    {
        button.setBounds(Pattern::button);
        first.setBounds(Pattern::firstField);
        second.setBounds(Pattern::secondField);
    }

    InputButton button;
    InputField first {"first"};
    InputField second {"second"};
};

struct MalformedPeer
{
    MalformedPeer()
    {
        messenger.onConnected = [this] { greet(); };
        messenger.onMessage = [this](const std::string& text)
        {
            const auto envelope = Protocol::open(text);
            Protocol::handleIf<Protocol::Resize>(
                envelope, [this](const auto& size) { answer(size); });
        };
        messenger.onDisconnected = [] { Apps::quit(); };
    }

    void greet()
    {
        if (mode() == "version")
        {
            messenger.send(Protocol::encode(Protocol::Hello {-1}));
            return;
        }

        sendGarbage();
        messenger.send(Protocol::encode(Protocol::FrameReady {1, 0}));
        messenger.send(Protocol::encode(Protocol::Hello {Protocol::version}));
        messenger.send(Protocol::encode(Protocol::Hello {-1}));
    }

    void sendGarbage()
    {
        for (const auto* text: {"",
                                "not json",
                                "{",
                                "[]",
                                "7",
                                "null",
                                "{\"type\":7,\"body\":[]}",
                                "{\"type\":\"frameReady\"}",
                                "{\"type\":\"frameReady\",\"body\":\"text\"}",
                                "{\"type\":\"frameReady\",\"body\":"
                                "{\"generation\":-1e300,\"index\":1e300}}",
                                "{\"type\":\"inputDone\",\"body\":{}}",
                                "{\"type\":\"inputDone\",\"body\":"
                                "{\"sequence\":99,\"kept\":false}}",
                                "{\"type\":\"cursor\",\"body\":{\"shape\":99}}",
                                "{\"type\":\"cursor\",\"body\":{\"shape\":[]}}",
                                "{\"type\":\"wantsFocus\",\"body\":{}}",
                                "{\"type\":\"nobody\",\"body\":{}}"})
            messenger.send(text);

        messenger.send(std::string(1 << 20, '['));
    }

    void answer(const Protocol::Resize& size)
    {
        if (answered)
            return;

        answered = true;
        sendGarbage();

        const auto generation = size.generation;

        for (const auto& bad: {Protocol::FrameReady {generation, -1},
                               Protocol::FrameReady {generation, 3},
                               Protocol::FrameReady {generation + 1, 0},
                               Protocol::FrameReady {0, 0}})
            messenger.send(Protocol::encode(bad));

        auto& device = GPU::Device::shared();
        const auto wrongSize = GPU::SharedTexture {device, 3, 3};
        textures.send(wrongSize, {generation, 0});
        textures.send(wrongSize, {generation + 7, 1});
        textures.send(wrongSize, {generation, 99});
        messenger.send(Protocol::encode(Protocol::FrameReady {generation, 0}));

        const auto pixels = Protocol::pixelSizeOf(size);
        const auto valid = GPU::SharedTexture {device, pixels.width, pixels.height};

        {
            auto frame = GPU::Frame {
                device, GPU::OffscreenTarget {valid.texture().nativeTexture()}};
            frame.beginPass({Pattern::changed});
        }

        const auto ready = Protocol::encode(Protocol::FrameReady {generation, 1});
        messenger.send(ready);
        messenger.send(ready);
        textures.send(valid, {generation, 1});
        textures.send(valid, {generation, 1});
    }

    bool answered = false;
    GPU::SharedTextureSender textures {getEnvValue(Protocol::texturesVariable)};
    IPC::Messenger messenger {getEnvValue(Protocol::channelVariable)};
};
} // namespace

int main(int argc, char* argv[])
{
    if (argc < 3)
        return 2;

    const auto wanted = std::string {argv[1]};

    if (wanted == "malformed" || wanted == "version")
        return Apps::run<MalformedPeer>(argc, argv);

    if (wanted == "animate")
        return UI::runRemoteView<AnimatedRoot>(argc, argv);

    if (wanted == "input")
        return UI::runRemoteView<InputRoot>(argc, argv);

    return UI::runRemoteView<PatternRoot>(argc, argv);
}
