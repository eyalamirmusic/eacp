#include "Common.h"
#include "RemoteViewPattern.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/Network/IPC/Messenger.h>
#include <eacp/TestSupport/Pixels.h>
#include <eacp/UI/Remote/RemoteInputQueue.h>
#include <eacp/UI/Remote/RemoteMessageWriter.h>
#include <eacp/UI/Remote/RemoteView.h>

#include <NanoTest/NanoTest.h>

#include <algorithm>
#include <limits>
#include <optional>

#ifndef _WIN32
#include <csignal>
#endif

using namespace nano;
using namespace eacp;

namespace RemoteViewInputTests
{
namespace
{
namespace Pattern = RemoteViewPattern;
namespace Protocol = UI::RemoteViewProtocol;
namespace Graphics = eacp::Graphics;
namespace KeyCode = Graphics::KeyCode;
using State = UI::RemoteView::State;
using Kind = Protocol::PointerKind;

constexpr auto testWait = Time::MS {15000};
constexpr auto promptly = Time::MS {1000};
constexpr auto hostSide = 100.f;
constexpr auto viewX = 20.f;
constexpr auto viewY = 10.f;

struct KeyRecorder final : UI::Component
{
    bool keyDown(const UI::KeyEvent& event) override
    {
        downs.add(event.characters);
        return keepsKeys;
    }

    bool keyUp(const UI::KeyEvent& event) override
    {
        ups.add(event.characters);
        return keepsKeys;
    }

    bool keepsKeys = false;
    Vector<std::string> downs;
    Vector<std::string> ups;
};

struct OuterView final : Graphics::View
{
    void keyDown(const Graphics::KeyEvent& event) override
    {
        downs.add(event.characters);
    }

    Vector<std::string> downs;
};

// A view of the harness's input mode with a field before it and one after it.
struct InputFixture
{
    InputFixture()
    {
        outer.addSubview(host);
        settle(host, root, hostSide);
        root.addAndMakeVisible(panel);
        panel.setBounds({0.f, 0.f, hostSide, hostSide});

        before.setWantsKeyboardFocus(true);
        after.setWantsKeyboardFocus(true);
        panel.addChildren({before, *view, after});
        view->setBounds({viewX, viewY, Pattern::smallSide, Pattern::smallSide});
        view->onStateChanged = [this](State state) { states.add(state); };
    }

    bool waitUntil(const std::function<bool()>& ready)
    {
        return Threads::runEventLoopUntil(
            [&]
            {
                image = host.renderToImage(1.f);
                return ready();
            },
            testWait);
    }

    bool waitToShowButton(const Graphics::Color& colour)
    {
        return waitUntil(
            [&]
            {
                return Testing::isOpaqueNear(
                    image.at((int) viewX + 5, (int) viewY + 5), colour);
            });
    }

    bool start() { return waitToShowButton(Pattern::initial); }

    int countOf(const std::string& line) const
    {
        const auto text = "\n" + Files::readFile(log.path());
        const auto wanted = "\n" + line + "\n";
        auto count = 0;

        for (auto at = text.find(wanted); at != std::string::npos;
             at = text.find(wanted, at + 1))
            ++count;

        return count;
    }

    bool waitForLine(const std::string& line, int count = 1)
    {
        return waitUntil([&] { return countOf(line) >= count; });
    }

    static Graphics::Point inView(float x, float y)
    {
        return {viewX + x, viewY + y};
    }

    void press(std::uint16_t code, const std::string& characters)
    {
        host.dispatchKeyEvent(keyOf(code, characters));
    }

    void pressTab(bool forwards)
    {
        auto event = keyOf(KeyCode::Tab, "\t");
        event.modifiers.shift = !forwards;
        host.dispatchKeyEvent(event);
    }

    TemporaryFile log {".log"};
    Vector<State> states;
    OuterView outer;
    UI::ComponentHost host;
    UI::Component root;
    KeyRecorder panel;
    KeyRecorder before;
    KeyRecorder after;
    std::optional<UI::RemoteView> view {
        std::in_place,
        Processes::ProcessOptions {.executable = EACP_REMOTE_VIEW_HARNESS,
                                   .arguments = {"input", log.path().str()}}};
    Graphics::Image image;
};

Protocol::Pointer pointerOf(Kind kind, float x, float deltaY = 0.f)
{
    return {.kind = kind, .x = x, .deltaY = deltaY};
}
} // namespace

auto tQueue = test("RemoteInputQueue/mergesMovesAndWheelStepsThatWait") = []
{
    auto sent = Vector<std::string> {};
    auto queue =
        UI::RemoteInputQueue {[&](const std::string& text) { sent.add(text); }};

    for (auto press = 0; press < UI::RemoteInputQueue::mostUnanswered; ++press)
        check(queue.add(pointerOf(Kind::Down, 0.f)));

    check(sent.size() == UI::RemoteInputQueue::mostUnanswered);

    for (auto step = 1; step <= 1000; ++step)
        check(queue.add(pointerOf(Kind::Moved, (float) step)));

    for (auto step = 0; step < 4; ++step)
        check(queue.add(pointerOf(Kind::Wheel, 0.f, 2.f)));

    check(queue.add(pointerOf(Kind::Up, 0.f)));
    check(queue.add(pointerOf(Kind::Moved, 7.f)));

    auto received = Vector<Protocol::Pointer> {};

    for (auto sequence = std::uint64_t {1}; !queue.isSettled(); ++sequence)
    {
        const auto input = queue.answered(sequence);
        check(input.has_value());

        if (!input.has_value())
            return;

        received.add(std::get<Protocol::Pointer>(*input));
    }

    check(!queue.answered(1).has_value());
    check(received.size() == UI::RemoteInputQueue::mostUnanswered + 4);

    const auto* waited = &received[UI::RemoteInputQueue::mostUnanswered];
    check(waited[0].kind == Kind::Moved && waited[0].x == 1000.f);
    check(waited[1].kind == Kind::Wheel && waited[1].deltaY == 8.f);
    check(waited[2].kind == Kind::Up);
    check(waited[3].kind == Kind::Moved && waited[3].x == 7.f);
};

auto tQueueFull = test("RemoteInputQueue/turnsAwayWhatItCannotHold") = []
{
    auto queue = UI::RemoteInputQueue {[](const std::string&) {}};
    auto taken = 0;

    while (taken < 10000 && queue.add(Protocol::Key {.keyCode = 1}))
        ++taken;

    check(taken
          == UI::RemoteInputQueue::mostUnanswered
                 + UI::RemoteInputQueue::mostWaiting);
    check(queue.answered(1).has_value());
    check(queue.add(Protocol::Key {.keyCode = 1}));
    check(!queue.add(Protocol::Key {.keyCode = 1}));
};

auto tPlausible = test("RemoteView/refusesImplausibleInput") = []
{
    const auto notANumber = std::numeric_limits<float>::quiet_NaN();

    check(Protocol::isPlausible(pointerOf(Kind::Moved, 5.f)));
    check(!Protocol::isPlausible(pointerOf(Kind::Moved, notANumber)));
    check(!Protocol::isPlausible(pointerOf((Kind) 99, 5.f)));
    check(!Protocol::isPlausible(Protocol::Pointer {.magnifyScale = 0.f}));
    check(!Protocol::isPlausible(Protocol::Key {}));
    check(!Protocol::isPlausible(Protocol::Key {.keyCode = 70000}));
    check(!Protocol::isPlausible(
        Protocol::Key {.characters = std::string(5000, 'a'), .keyCode = 1}));

    const auto longest =
        Protocol::Key {.characters = std::string(128, '\x01'),
                       .charactersIgnoringModifiers = std::string(128, '\x01'),
                       .keyCode = 1};
    check(Protocol::isPlausible(longest));
    check(Protocol::open(Protocol::encode(longest)).type == "key");
};

auto tWriter = test("RemoteMessageWriter/returnsWhileThePeerReadsNothing") = []
{
    const auto name = "rv-writer-" + TemporaryFile {}.path().stem();
    auto listener = IPC::ChannelServer {name};
    auto messenger = IPC::Messenger {name};
    auto silentPeer = listener.accept(testWait);

    check(silentPeer.has_value());
    check(Time::waitUntil([&] { return messenger.isConnected(); }, testWait));

    auto writer = std::optional<UI::RemoteMessageWriter> {std::in_place, messenger};
    const auto deadline = Time::Deadline {promptly};

    for (auto count = 0; count < 10; ++count)
        writer->write(std::string(1 << 20, 'a'));

    check(!deadline.expired());
    silentPeer.reset();
    writer.reset();
    check(!deadline.expired());
};

auto tClick = test("RemoteView/aClickChangesTheChild") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = InputFixture {};
    check(fixture.start());

    click(fixture.host, InputFixture::inView(5.f, 6.f));
    check(fixture.waitToShowButton(Pattern::changed));
    check(fixture.waitForLine("up 5 6"));
    check(fixture.countOf("down 5 6 x1") == 1);

    click(fixture.host, InputFixture::inView(5.f, 6.f), 2);
    check(fixture.waitForLine("double"));
    check(fixture.countOf("double") == 1);

    auto special = mouseAt(InputFixture::inView(5.f, 6.f));
    special.button = Graphics::MouseButton::Right;
    special.modifiers.shift = true;
    fixture.host.mouseDown(special);
    check(fixture.waitForLine("special down 5 6 x1"));
};

auto tDrag = test("RemoteView/aDragGoesOnOutsideTheView") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = InputFixture {};
    check(fixture.start());

    fixture.host.mouseDown(mouseAt(InputFixture::inView(5.f, 5.f)));
    fixture.host.mouseDragged(mouseAt(InputFixture::inView(-15.f, 80.f)));
    check(fixture.waitForLine("drag -15 80"));

    fixture.host.mouseUp(mouseAt(InputFixture::inView(-16.f, 81.f)));
    check(fixture.waitForLine("up -16 81"));
    check(fixture.waitForLine("exit"));
    check(fixture.countOf("cancel") == 0);
};

auto tHover = test("RemoteView/hoverAndCursorFollowTheChild") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    using Cursor = Graphics::MouseCursor;

    auto fixture = InputFixture {};
    check(fixture.start());

    const auto cursorIs = [&](Cursor::Shape shape)
    { return fixture.host.getMouseCursor() == shape; };

    fixture.host.mouseMoved(mouseAt(InputFixture::inView(5.f, 5.f)));
    check(fixture.waitForLine("enter"));
    check(fixture.waitUntil([&] { return cursorIs(Cursor::PointingHand); }));

    fixture.host.mouseMoved(mouseAt(InputFixture::inView(25.f, 5.f)));
    check(fixture.waitForLine("exit"));
    check(fixture.waitUntil([&] { return cursorIs(Cursor::IBeam); }));

    fixture.host.mouseMoved(mouseAt({1.f, 1.f}));
    check(cursorIs(Cursor::Default));
    check(fixture.waitUntil(
        [&] { return fixture.view->getMouseCursor() == Cursor::Default; }));
};

auto tWheel = test("RemoteView/wheelAndPinchReachTheChild") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = InputFixture {};
    check(fixture.start());

    auto event = mouseAt(InputFixture::inView(5.f, 5.f));
    event.delta = {1.f, -3.f};
    fixture.host.mouseWheel(event);
    check(fixture.waitForLine("wheel 1 -3"));

    event.magnifyScale = 1.5f;
    fixture.host.mouseMagnify(event);
    check(fixture.waitForLine("magnify 1.5"));
};

auto tTyping = test("RemoteView/onlyAKeyTheChildLeavesReachesTheParentsOnce") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = InputFixture {};
    check(fixture.start());

    click(fixture.host, InputFixture::inView(25.f, 5.f));
    check(fixture.view->hasKeyboardFocus());
    check(fixture.waitForLine("first focus"));

    fixture.press(KeyCode::A, "a");
    fixture.press(KeyCode::Z, "z");
    fixture.host.keyUp(keyOf(KeyCode::Z, "z"));
    fixture.press(KeyCode::B, "b");
    fixture.press(KeyCode::Z, "z");

    const auto wanted = Vector<std::string> {"z", "z"};

    check(fixture.waitUntil([&] { return fixture.outer.downs.size() >= 2; }));
    check(fixture.waitUntil([&] { return !fixture.panel.ups.empty(); }));
    check(fixture.countOf("first key a") == 1);
    check(fixture.countOf("first key z") == 2);
    check(fixture.countOf("first release z") == 1);
    check(fixture.countOf("first key b") == 1);

    fixture.press(KeyCode::C, "c");
    check(fixture.waitForLine("first key c"));
    check(fixture.panel.downs == wanted);
    check(fixture.outer.downs == wanted);
    check(fixture.panel.ups == Vector<std::string> {"z"});

    fixture.panel.keepsKeys = true;
    fixture.press(KeyCode::Z, "z");
    check(fixture.waitUntil([&] { return fixture.panel.downs.size() == 3; }));
    check(fixture.outer.downs == wanted);
};

auto tTab = test("RemoteView/tabGoesThroughTheChildAndOn") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = InputFixture {};
    check(fixture.start());

    fixture.before.grabKeyboardFocus();
    fixture.pressTab(true);
    check(fixture.view->hasKeyboardFocus());
    check(fixture.waitForLine("first focus"));

    fixture.pressTab(true);
    check(fixture.waitForLine("second focus"));
    fixture.pressTab(true);
    check(fixture.waitUntil([&] { return fixture.after.hasKeyboardFocus(); }));
    check(fixture.waitForLine("second blur"));

    fixture.pressTab(false);
    check(fixture.view->hasKeyboardFocus());
    check(fixture.waitForLine("second focus", 2));
    fixture.pressTab(false);
    check(fixture.waitForLine("first focus", 2));
    fixture.pressTab(false);
    check(fixture.waitUntil([&] { return fixture.before.hasKeyboardFocus(); }));
};

auto tFocus = test("RemoteView/theChildRemembersItsFocusedComponent") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = InputFixture {};
    check(fixture.start());

    click(fixture.host, InputFixture::inView(25.f, 25.f));
    check(fixture.waitForLine("second focus"));

    fixture.after.grabKeyboardFocus();
    check(fixture.waitForLine("second blur"));

    fixture.view->grabKeyboardFocus();
    check(fixture.waitForLine("second focus", 2));
    check(fixture.countOf("first focus") == 0);

    fixture.press(KeyCode::A, "a");
    check(fixture.waitForLine("second key a"));
};

auto tAsksForFocus = test("RemoteView/takesFocusWhenAChildComponentGrabsIt") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = InputFixture {};
    check(fixture.start());
    fixture.before.grabKeyboardFocus();

    fixture.host.mouseWheel(mouseAt(InputFixture::inView(25.f, 25.f)));
    check(fixture.waitUntil([&] { return fixture.view->hasKeyboardFocus(); }));

    fixture.press(KeyCode::A, "a");
    check(fixture.waitForLine("second key a"));
};

auto tHiddenMidDrag = test("RemoteView/leavesNoButtonHeldWhenHiddenOrRemoved") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    for (const auto isRemoved: {false, true})
    {
        auto fixture = InputFixture {};
        check(fixture.start());

        click(fixture.host, InputFixture::inView(25.f, 5.f));
        fixture.host.mouseDown(mouseAt(InputFixture::inView(5.f, 5.f)));
        check(fixture.waitForLine("down 5 5 x1"));

        if (isRemoved)
            fixture.panel.removeChildComponent(*fixture.view);
        else
            fixture.view->setVisible(false);

        check(fixture.waitForLine("cancel"));
        check(fixture.waitForLine("exit"));

        if (isRemoved)
            check(fixture.waitForLine("first blur"));
    }
};

#ifndef _WIN32
auto tHung = test("RemoteView/aHungChildNeverHoldsUpTheHost") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    for (const auto wakesUp: {false, true})
    {
        auto fixture = InputFixture {};
        check(fixture.start());

        click(fixture.host, InputFixture::inView(25.f, 5.f));
        check(fixture.waitForLine("first focus"));

        const auto processId = (pid_t) fixture.view->getProcessId();
        check(::kill(processId, SIGSTOP) == 0);

        const auto inButton = mouseAt(InputFixture::inView(5.f, 5.f));
        auto deadline = Time::Deadline {promptly};

        for (auto count = 0; count < 5000; ++count)
            fixture.host.mouseMoved(inButton);

        check(fixture.view->getState() == State::Running);

        fixture.host.mouseDown(inButton);

        for (auto count = 0; count < 1000; ++count)
            fixture.press(KeyCode::A, "a");

        fixture.host.mouseUp(inButton);

        check(!deadline.expired());
        check(fixture.view->getState() == State::Unresponsive);
        check(!fixture.panel.downs.empty());
        check(fixture.waitUntil(
            [&] { return fixture.states.contains(State::Unresponsive); }));

        if (wakesUp)
        {
            check(::kill(processId, SIGCONT) == 0);
            check(fixture.waitUntil(
                [&] { return fixture.view->getState() == State::Running; }));
            check(fixture.waitForLine("cancel"));
            check(fixture.countOf("down 5 5 x1") == 1);

            click(fixture.host, InputFixture::inView(6.f, 6.f));
            check(fixture.waitForLine("up 6 6"));
        }

        deadline = Time::Deadline {promptly};
        fixture.view.reset();
        check(!deadline.expired());
        check(::kill(processId, 0) != 0);
    }
};
#endif
} // namespace RemoteViewInputTests
