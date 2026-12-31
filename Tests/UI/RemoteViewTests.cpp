#include "Common.h"
#include "RemoteViewPattern.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/GPU/Sharing/SharedTextureLink.h>
#include <eacp/Network/IPC/Messenger.h>
#include <eacp/TestSupport/Pixels.h>
#include <eacp/UI/Remote/RemoteView.h>
#include <eacp/UI/Remote/RemoteViewMessages.h>

#include <NanoTest/NanoTest.h>

#include <limits>
#include <optional>

#ifndef _WIN32
#include <csignal>
#endif

using namespace nano;
using namespace eacp;

namespace RemoteViewTests
{
namespace
{
namespace Pattern = RemoteViewPattern;
namespace Protocol = UI::RemoteViewProtocol;
namespace Graphics = eacp::Graphics;
using State = UI::RemoteView::State;

constexpr auto testWait = Time::MS {15000};
constexpr auto promptly = Time::MS {1000};
constexpr auto hostSide = 100.f;
constexpr auto viewX = 20.f;
constexpr auto viewY = 10.f;

const auto backdrop = Graphics::Color::white();

bool isAlive(long processId)
{
#ifdef _WIN32
    return false;
#else
    return ::kill((pid_t) processId, 0) == 0;
#endif
}

struct Cover final : UI::Component
{
    void paint(UI::Graphics& g) override
    {
        g.setColour(Graphics::Color::black());
        g.fillRect(getLocalBounds());
    }
};

struct Signal
{
    void raise() const { Files::writeFile(file.path(), "go"); }

    TemporaryFile file {".signal"};
};

Processes::ProcessOptions harnessOptions(const std::string& mode,
                                         const Signal& signal)
{
    return {.executable = EACP_REMOTE_VIEW_HARNESS,
            .arguments = {mode, signal.file.path().str()}};
}

struct RemoteFixture
{
    explicit RemoteFixture(const std::string& mode)
    {
        view.emplace(harnessOptions(mode, signal));
        view->onStateChanged = [this](State state) { states.add(state); };

        settle(host, root, hostSide);
        root.addAndMakeVisible(panel);
        panel.setBounds({0.f, 0.f, hostSide, hostSide});
        panel.addAndMakeVisible(*view);
        setSide(Pattern::smallSide);
    }

    void setSide(float side) { view->setBounds({viewX, viewY, side, side}); }

    // In the view's coordinates.
    Graphics::Color at(float x, float y) const
    {
        return image.at((int) (viewX + x), (int) (viewY + y));
    }

    bool shows(float x, float y, const Graphics::Color& colour) const
    {
        return Testing::isOpaqueNear(at(x, y), colour);
    }

    bool renderUntil(const std::function<bool()>& ready)
    {
        return Threads::runEventLoopUntil(
            [&]
            {
                image = host.renderToImage(1.f);
                return ready();
            },
            testWait);
    }

    bool waitToShow(float x, float y, const Graphics::Color& colour)
    {
        return renderUntil([&] { return shows(x, y, colour); });
    }

    // The background and the corner, as the harness lays them out for `side`.
    bool waitForPattern(float side, const Graphics::Color& colour)
    {
        return renderUntil([&] { return showsPattern(side, colour); });
    }

    bool showsPattern(float side, const Graphics::Color& colour) const
    {
        const auto inCorner = side - Pattern::cornerSide;

        return shows(0.f, 0.f, colour)
               && shows(inCorner - 1.f, inCorner - 1.f, colour)
               && shows(inCorner, inCorner, Pattern::corner)
               && shows(side - 1.f, side - 1.f, Pattern::corner);
    }

    Signal signal;
    Vector<State> states;
    UI::ComponentHost host;
    UI::Component root;
    UI::Component panel;
    std::optional<UI::RemoteView> view;
    Graphics::Image image;
};
} // namespace

auto tUnsupported = test("RemoteView/isEndedWhereUnsupported") = []
{
    if (UI::RemoteView::isSupported())
        return;

    auto states = Vector<State> {};
    auto view = UI::RemoteView {harnessOptions("pattern", {})};
    view.onStateChanged = [&](State state) { states.add(state); };

    check(view.getState() == State::Ended);
    check(Threads::runEventLoopUntil([&] { return !states.empty(); }, testWait));
};

auto tMessages = test("RemoteView/messagesSurviveTheTripAndGarbageDoesNot") = []
{
    const auto text = Protocol::encode(Protocol::Resize {7, 40.f, 30.5f, 2.f});
    auto received = Protocol::Resize {};

    check(Protocol::handleIf<Protocol::Resize>(
        Protocol::open(text), [&](const auto& size) { received = size; }));
    check(received.generation == 7);
    check(Protocol::pixelSizeOf(received) == Protocol::PixelSize {80, 61});
    check(Protocol::isDrawable(received));

    check(!Protocol::handleIf<Protocol::Hello>(Protocol::open(text),
                                               [](const auto&) {}));
    check(Protocol::open(text + std::string(5000, ' ')).type.empty());
    check(Protocol::open("{").type.empty());

    const auto infinity = std::numeric_limits<float>::infinity();
    const auto notANumber = std::numeric_limits<float>::quiet_NaN();

    for (const auto& bad: {Protocol::Resize {0, 10.f, 10.f, 1.f},
                           Protocol::Resize {1, 0.f, 10.f, 1.f},
                           Protocol::Resize {1, 10.f, -1.f, 1.f},
                           Protocol::Resize {1, -10.f, -10.f, -1.f},
                           Protocol::Resize {1, 9000.f, 10.f, 1.f},
                           Protocol::Resize {1, infinity, 10.f, 1.f},
                           Protocol::Resize {1, 10.f, 10.f, notANumber}})
        check(!Protocol::isDrawable(bad));
};

auto tShows = test("RemoteView/showsTheChildAtItsPosition") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = RemoteFixture {"pattern"};

    check(fixture.waitForPattern(Pattern::smallSide, Pattern::initial));
    check(fixture.shows(-1.f, 0.f, backdrop));
    check(fixture.shows(0.f, -1.f, backdrop));
    check(fixture.shows(Pattern::smallSide, 20.f, backdrop));
    check(fixture.view->getState() == State::Running);
    check(fixture.states == Vector<State> {State::Running});
};

auto tClipped = test("RemoteView/isClippedAndCoveredLikeAnyComponent") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = RemoteFixture {"pattern"};
    check(fixture.waitForPattern(Pattern::smallSide, Pattern::initial));

    auto cover = Cover {};
    fixture.root.addAndMakeVisible(cover);
    cover.setBounds({viewX + 5.f, viewY + 5.f, 10.f, 10.f});
    fixture.panel.setBounds({0.f, 0.f, viewX + 25.f, hostSide});

    fixture.image = fixture.host.renderToImage(1.f);

    check(fixture.shows(4.f, 4.f, Pattern::initial));
    check(fixture.shows(10.f, 10.f, Graphics::Color::black()));
    check(fixture.shows(24.f, 20.f, Pattern::initial));
    check(fixture.shows(25.f, 20.f, backdrop));
};

auto tChanges = test("RemoteView/followsAChangeInTheChild") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = RemoteFixture {"pattern"};
    check(fixture.waitForPattern(Pattern::smallSide, Pattern::initial));

    fixture.signal.raise();
    check(fixture.waitForPattern(Pattern::smallSide, Pattern::changed));
};

auto tHidden = test("RemoteView/catchesUpOnceShownAgain") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = RemoteFixture {"pattern"};
    check(fixture.waitForPattern(Pattern::smallSide, Pattern::initial));

    fixture.view->setVisible(false);
    fixture.signal.raise();
    check(fixture.waitToShow(5.f, 5.f, backdrop));
    Threads::runEventLoopFor(Time::MS {100});

    fixture.view->setVisible(true);
    check(fixture.waitForPattern(Pattern::smallSide, Pattern::changed));
};

auto tAnimates = test("RemoteView/recyclesItsBuffersWhileTheChildAnimates") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    constexpr auto moreThanEveryBuffer = 12;

    auto fixture = RemoteFixture {"animate"};
    check(fixture.waitToShow(5.f, 5.f, Pattern::initial));

    const auto renders = fixture.view->getRenderCount();
    check(fixture.renderUntil(
        [&]
        {
            return fixture.view->getRenderCount() >= renders + moreThanEveryBuffer;
        }));
    check(fixture.shows(5.f, 5.f, Pattern::initial));
};

auto tIdle = test("RemoteView/rendersNothingWhileTheChildIsStill") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = RemoteFixture {"pattern"};
    check(fixture.waitForPattern(Pattern::smallSide, Pattern::initial));

    const auto settled = [&]
    {
        const auto before = fixture.view->getRenderCount();
        Threads::runEventLoopFor(Time::MS {100});
        fixture.host.renderToImage(1.f);
        return fixture.view->getRenderCount() == before;
    };

    const auto deadline = Time::Deadline {testWait};

    while (!settled() && !deadline.expired())
        continue;

    check(settled());
};

auto tResizes = test("RemoteView/holdsTheOldFrameUntilTheNewSizeArrives") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = RemoteFixture {"slow"};
    check(fixture.waitForPattern(Pattern::smallSide, Pattern::initial));

    for (auto side = Pattern::smallSide + 1.f; side <= Pattern::largeSide; ++side)
    {
        fixture.setSide(side);
        fixture.image = fixture.host.renderToImage(1.f);
        check(fixture.showsPattern(Pattern::smallSide, Pattern::initial));
        check(fixture.shows(Pattern::smallSide, 5.f, backdrop));
    }

    Threads::runEventLoopFor(Time::MS {100});
    fixture.image = fixture.host.renderToImage(1.f);
    check(fixture.showsPattern(Pattern::smallSide, Pattern::initial));

    fixture.signal.raise();
    check(fixture.waitForPattern(Pattern::largeSide, Pattern::changed));

    fixture.setSide(Pattern::smallSide);
    check(fixture.waitForPattern(Pattern::smallSide, Pattern::changed));
    check(fixture.shows(Pattern::smallSide, 5.f, backdrop));
};

auto tCrash = test("RemoteView/keepsTheLastFrameWhenTheChildDies") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = RemoteFixture {"crash"};
    check(fixture.waitForPattern(Pattern::smallSide, Pattern::initial));

    fixture.signal.raise();
    check(
        fixture.renderUntil([&] { return fixture.states.contains(State::Ended); }));

    check(fixture.view->getState() == State::Ended);
    check(fixture.view->hasFrame());

    fixture.setSide(Pattern::largeSide);
    fixture.image = fixture.host.renderToImage(1.f);
    check(fixture.showsPattern(Pattern::smallSide, Pattern::initial));
    check(fixture.states == Vector<State> {State::Running, State::Ended});
};

auto tKilled = test("RemoteView/keepsTheLastFrameWhenKilled") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = RemoteFixture {"pattern"};
    check(fixture.waitForPattern(Pattern::smallSide, Pattern::initial));

    fixture.view->killProcess();
    check(
        fixture.renderUntil([&] { return fixture.states.contains(State::Ended); }));

    check(fixture.view->hasFrame());
    check(fixture.showsPattern(Pattern::smallSide, Pattern::initial));
};

auto tNeverStarts = test("RemoteView/endsWhenTheProcessCannotStart") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    for (const auto* executable: {EACP_REMOTE_VIEW_HARNESS, "/no/such/program"})
    {
        auto states = Vector<State> {};
        auto view = UI::RemoteView {{.executable = executable}};
        view.onStateChanged = [&](State state) { states.add(state); };

        check(Threads::runEventLoopUntil([&] { return !states.empty(); }, testWait));
        check(states == Vector<State> {State::Ended});
        check(!view.hasFrame());
    }
};

auto tMalformed = test("RemoteView/survivesMalformedMessages") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = RemoteFixture {"malformed"};

    check(fixture.waitToShow(5.f, 5.f, Pattern::changed));
    check(fixture.view->getState() == State::Running);
};

auto tVersion = test("RemoteView/refusesAnotherProtocolVersion") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = RemoteFixture {"version"};

    check(fixture.renderUntil([&] { return !fixture.states.empty(); }));
    check(fixture.states == Vector<State> {State::Ended});
};

auto tDestroyed = test("RemoteView/leavesNoProcessBehind") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    for (const auto isRunning: {false, true})
    {
        auto fixture = RemoteFixture {"pattern"};

        if (isRunning)
            check(fixture.waitForPattern(Pattern::smallSide, Pattern::initial));

        const auto processId = fixture.view->getProcessId();
        check(processId > 0);

        const auto deadline = Time::Deadline {promptly};
        fixture.view.reset();

        check(!deadline.expired());
        check(!isAlive(processId));

        fixture.image = fixture.host.renderToImage(1.f);
        check(fixture.shows(5.f, 5.f, backdrop));
    }
};

auto tDestroyedInCallback = test("RemoteView/canBeDestroyedByItsCallback") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    auto fixture = RemoteFixture {"pattern"};
    fixture.view->onStateChanged = [&](State) { fixture.view.reset(); };

    check(fixture.renderUntil([&] { return !fixture.view.has_value(); }));
};

auto tHostGone = test("RemoteViewClient/exitsWhenTheHostGoesAway") = []
{
    if (!UI::RemoteView::isSupported())
        return;

    const auto signal = Signal {};
    const auto channelName = "rv-test-" + signal.file.path().stem();
    auto greeted = false;

    auto receiver = std::optional<GPU::SharedTextureReceiver> {
        std::in_place,
        GPU::Device::shared(),
        [](GPU::SharedTexture, const GPU::SharedTextureTag&) {}};
    auto server = std::optional<IPC::MessageServer> {std::in_place, channelName};
    server->onClient = [&](IPC::Messenger& client)
    { client.onMessage = [&](const std::string&) { greeted = true; }; };

    auto options = harnessOptions("pattern", signal);
    options.environment = {
        {std::string {Protocol::channelVariable}, channelName},
        {std::string {Protocol::texturesVariable}, receiver->address()}};
    auto child = Processes::Process {std::move(options)};

    check(Threads::runEventLoopUntil([&] { return greeted; }, testWait));

    server.reset();

    check(Time::waitUntil([&] { return !child.isRunning(); }, testWait));
    check(child.wait() == 0);
};
} // namespace RemoteViewTests
