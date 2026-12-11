#include "X11TestSupport-Linux.h"
#include "../HostedLoopPump-Linux.h"

#include <eacp/Graphics/Graphics/Keyboard.h>
#include <eacp/Graphics/Window/EmbeddedView.h>

#include <linux/input-event-codes.h>
#include <optional>
#include <string>

// The Linux EmbeddedView against a real server, with the test playing host:
// its own xcb connection creates the parent window, and eacp is driven only by
// poll()ing getEventLoopFd() and calling pumpEventLoop() - never runEventLoop,
// because a DAW's loop is the host's and eacp's never runs at all (plan.md D1,
// D6). That is also why this is a binary with a plain main: pumpEventLoop
// refuses re-entry, so every case inside Apps::run would pump nothing.
//
// Every case self-skips without an X server, unless EACP_REQUIRE_DISPLAY=1,
// and the cases that drive the seat skip again under Xwayland, whose pointer
// and keyboard belong to the compositor. Scripts/with-xvfb runs them for real.

using namespace nano;
using namespace eacp;
using namespace eacp::Graphics;

namespace
{
constexpr auto embeddedTestTimeout = Time::MS {5000};

// Long enough that a round trip on the test's own connection is not waited out
// in one go: a state this file checks for often arrives with no event of
// eacp's behind it, so the predicate has to be asked again whatever the loop
// is doing.
constexpr auto embeddedPumpSlice = Time::MS {8};

// The GPU module itself is one layer further up, and Tests/GPU's
// Present/anEmbeddedViewPresentsIntoItsHost is where a real swapchain goes
// into one of these.
using PresentingView = X11PresentingView<RecordingView>;

// The host, its window and the surface inside it, in the order they have to go
// away in: the content view outlives the surface that was drawn against it.
// The host window belongs to another client, exactly as a DAW's does.
struct EmbeddedHost
{
    EmbeddedHost(int width = 600, int height = 400)
        : host(connection, width, height, "eacp embedded view tests")
    {
        pump.pumpUntil([this] { return host.isUp(); });

        view.emplace(reinterpret_cast<void*>((uintptr_t) host.window));
        view->setContentView(content);

        pump.pumpUntil([this] { return isUp(); });

        waitForHostToSettle();
    }

    // A window manager answers a map with a configure of its own, on its own
    // time, and a surface that has not been placed follows the host: a size a
    // case sets while one of those is still in flight would be overwritten by
    // it. Nothing is asserted here - a host that never settles is the window
    // manager's business, and the case that follows says so itself.

    ~EmbeddedHost() { view.reset(); }

    bool isUp() { return isMapped(connection, id()); }

    // Not const: an EmbeddedView's handle is the surface's own, and asking for
    // it is not a const question anywhere.
    xcb_window_t id()
    {
        return view ? (xcb_window_t) (uintptr_t) view->getHandle() : XCB_NONE;
    }

    TestGeometry childGeometry() { return geometryOf(connection, id()); }

    void waitForHostToSettle()
    {
        auto deadline = Time::Deadline {embeddedTestTimeout};
        auto last = host.geometry();

        while (!deadline.expired())
        {
            pump.pumpFor(Time::MS {120});

            const auto now = host.geometry();

            if (now.found && now.width == last.width && now.height == last.height)
                return;

            last = now;
        }
    }

    // Waits for the server to agree, which is a round trip on the test's own
    // connection and so has nothing to do with what eacp has processed.
    bool waitForChildSize(int width, int height)
    {
        return pump.pumpUntil(
            [&]
            {
                const auto geometry = childGeometry();

                return geometry.found && geometry.width == width
                       && geometry.height == height;
            });
    }

    RecordingView content;
    TestConnection connection;
    HostWindow host;
    HostedLoopPump pump {.timeout = embeddedTestTimeout, .slice = embeddedPumpSlice};
    std::optional<EmbeddedView> view;
};

// The protocol errors the backend logs go through LOG like everything else, so
// a case that must not provoke one reads them back out of a log file of its
// own. Nothing else in this process writes there.
struct LogCapture
{
    LogCapture() { setLogFile(file.path().str()); }

    ~LogCapture() { setLogFile({}); }

    LogCapture(const LogCapture&) = delete;
    LogCapture& operator=(const LogCapture&) = delete;

    std::string read() const { return Files::readFile(file.path()); }

    TemporaryFile file {".log"};
};

// Every thread this process has, which is how a pacing timer that outlived the
// view it was pacing shows itself: one thread per Threads::Timer.
int threadCount()
{
    return Files::listDirectory("/proc/self/task")
        .countIf([](const Files::DirectoryEntry& entry)
                 { return entry.kind == Files::EntryKind::directory; });
}

bool threadCountSettlesTo(int expected)
{
    const auto deadline = Time::Deadline {Time::MS {2000}};

    while (threadCount() != expected)
    {
        if (deadline.expired())
            return false;

        Time::sleep(Time::MS {1});
    }

    return true;
}
} // namespace

// The one case that does not self-skip.
auto tServerIsPresentWhenRequired =
    test("EmbeddedView/aServerIsPresentWhenRequired") = []
{ checkDisplayPresentWhenRequired(x11DisplaySelected(), "X server", "DISPLAY"); };

// No server to ask, no id to be given: what the host gets back is the surface
// a headless build makes, and everything on it still answers.
auto tNoHostIdIsSurfaceless =
    test("EmbeddedView/aSurfaceWithNoHostIdIsHeadlessAndSafe") = []
{
    auto content = RecordingView {};
    auto embedded = EmbeddedView {nullptr, {320, 200}};

    embedded.setContentView(content);

    check(embedded.getHandle() == nullptr, "a surface was made with no host id");

    // Laid out at the options' size, with nothing to lay it out on: the same
    // thing a headless toplevel gives its content view.
    check(content.getBounds().w == 320.f,
          "the content view of a surfaceless EmbeddedView was left at no size");
    check(content.getBounds().h == 200.f);

    embedded.setBounds({10.f, 10.f, 100.f, 80.f});

    check(content.getBounds().w == 100.f, "a placed surface did not lay out");
    check(content.getBounds().h == 80.f);

    embedded.setSize(200, 150);

    check(content.getBounds().w == 200.f);
    check(content.getBounds().h == 150.f);

    embedded.setPixelsPerPoint(2.f);

    // A placed surface keeps the points it was placed at and would cover twice
    // as many pixels; only one that is filling its host trades the other way.
    check(content.getBounds().w == 200.f);
    check(content.getBounds().h == 150.f);

    embedded.setVisible(false);
    embedded.setVisible(true);

    check(embedded.getBounds().w == 200.f);
    check(embedded.isVisible());
};

auto tChildFillsTheHost =
    test("EmbeddedView/theSurfaceIsAChildOfTheHostFillingIt") = []
{
    if (!x11DisplaySelected())
        return;

    auto embedded = EmbeddedHost {600, 400};

    check(embedded.host.isUp(), "the host window never came up");

    if (!checkArrived(embedded.id() != XCB_NONE, "no child window was made"))
        return;

    check(parentOf(embedded.connection, embedded.id()) == embedded.host.window,
          "the surface is not a child of the host's window");

    const auto geometry = embedded.childGeometry();
    const auto host = embedded.host.geometry();

    // Against the host's own geometry rather than the size it was asked for:
    // what a window manager gave the host is the host's business, and what is
    // being checked is that the surface fills it.
    check(geometry.found);
    check(host.found);
    check(host.width > 0);
    check(geometry.x == 0);
    check(geometry.y == 0);
    check(geometry.width == host.width);
    check(geometry.height == host.height);

    // In points, which are pixels until a host says otherwise.
    check(embedded.content.getBounds().w == (float) host.width);
    check(embedded.content.getBounds().h == (float) host.height);
};

auto tSetBoundsPlacesTheSurface =
    test("EmbeddedView/setBoundsPlacesTheSurfaceInTheHost") = []
{
    if (!x11DisplaySelected())
        return;

    auto embedded = EmbeddedHost {600, 400};

    if (!checkArrived(embedded.id() != XCB_NONE))
        return;

    embedded.view->setBounds({20.f, 30.f, 200.f, 150.f});

    check(embedded.waitForChildSize(200, 150),
          "the server never gave the surface the size it was placed at");

    const auto geometry = embedded.childGeometry();

    check(geometry.x == 20);
    check(geometry.y == 30);

    check(embedded.content.getBounds().w == 200.f);
    check(embedded.content.getBounds().h == 150.f);
    check(embedded.view->getBounds().x == 20.f);
};

auto tSetSizeResizesAboutTheTopLeft =
    test("EmbeddedView/setSizeResizesAboutTheTopLeft") = []
{
    if (!x11DisplaySelected())
        return;

    auto embedded = EmbeddedHost {600, 400};

    if (!checkArrived(embedded.id() != XCB_NONE))
        return;

    const auto before = embedded.host.geometry();

    embedded.view->setSize(320, 240);

    // The whole geometry inside the wait: setSize leaves the surface
    // following, so a late configure of the host's would put it back and a
    // size read after the wait could be either one.
    check(embedded.pump.pumpUntil(
              [&]
              {
                  const auto geometry = embedded.childGeometry();

                  return geometry.found && geometry.width == 320
                         && geometry.height == 240 && geometry.x == 0
                         && geometry.y == 0;
              }),
          "the server never gave the surface the size it was set to");

    const auto after = embedded.host.geometry();

    check(after.width == before.width && after.height == before.height,
          "the host resized under the case, which is not what it measures");

    check(embedded.content.getBounds().w == 320.f);
    check(embedded.content.getBounds().h == 240.f);
};

auto tSurfaceFollowsTheHost =
    test("EmbeddedView/theSurfaceFollowsTheHostUntilItIsPlaced") = []
{
    if (!x11DisplaySelected())
        return;

    auto embedded = EmbeddedHost {600, 400};

    if (!checkArrived(embedded.id() != XCB_NONE))
        return;

    // The size the host ends up at is the window manager's to decide - mutter
    // hands out a pixel more than it was asked for - so what is checked is
    // that the surface is the host's size, whatever the host's size became.
    embedded.host.resizeTo(500, 300);

    check(embedded.pump.pumpUntil(
              [&]
              {
                  const auto host = embedded.host.geometry();
                  const auto child = embedded.childGeometry();

                  return host.found && child.found && host.width != 600
                         && child.width == host.width && child.height == host.height;
              }),
          "the surface did not follow the host's resize");

    const auto followed = embedded.host.geometry();

    check(embedded.content.getBounds().w == (float) followed.width);
    check(embedded.content.getBounds().h == (float) followed.height);

    // From here the host's layout is the authority, and the automatic sizing
    // is off for good.
    embedded.view->setBounds({0.f, 0.f, 200.f, 100.f});

    check(embedded.waitForChildSize(200, 100));

    embedded.host.resizeTo(640, 480);

    // Long enough for a configure to have been seen and acted on.
    embedded.pump.pumpFor(Time::MS {300});

    const auto geometry = embedded.childGeometry();

    check(geometry.width == 200, "a placed surface followed the host anyway");
    check(geometry.height == 100);
    check(embedded.content.getBounds().w == 200.f);
};

auto tPixelsPerPointHalvesThePoints =
    test("EmbeddedView/pixelsPerPointHalvesTheContentPointSize") = []
{
    if (!x11DisplaySelected())
        return;

    auto embedded = EmbeddedHost {600, 400};

    if (!checkArrived(embedded.id() != XCB_NONE))
        return;

    embedded.view->setPixelsPerPoint(2.f);

    embedded.pump.pumpFor(Time::MS {100});

    // The host's window is the same number of pixels as it was: what changed
    // is how many points they are worth.
    const auto geometry = embedded.childGeometry();

    check(geometry.width == 600);
    check(geometry.height == 400);

    check(embedded.content.getBounds().w == 300.f,
          "the content view was not re-laid out in the host's points");
    check(embedded.content.getBounds().h == 200.f);
};

auto tPixelsPerPointPlacesInPixels =
    test("EmbeddedView/pixelsPerPointPlacesTheSurfaceInPixels") = []
{
    if (!x11DisplaySelected())
        return;

    auto embedded = EmbeddedHost {600, 400};

    if (!checkArrived(embedded.id() != XCB_NONE))
        return;

    embedded.view->setPixelsPerPoint(2.f);
    embedded.view->setBounds({10.f, 20.f, 150.f, 100.f});

    check(embedded.waitForChildSize(300, 200),
          "a placed surface was not sized in the host's pixels");

    const auto geometry = embedded.childGeometry();

    check(geometry.x == 20);
    check(geometry.y == 40);

    check(embedded.content.getBounds().w == 150.f);
    check(embedded.content.getBounds().h == 100.f);
};

auto tVisibilityMapsAndUnmaps =
    test("EmbeddedView/setVisibleUnmapsAndMapsTheSurface") = []
{
    if (!x11DisplaySelected())
        return;

    auto embedded = EmbeddedHost {400, 300};

    if (!checkArrived(embedded.id() != XCB_NONE))
        return;

    auto* probe = embedded.connection.connection;
    const auto child = embedded.id();

    embedded.view->setVisible(false);

    check(embedded.pump.pumpUntil([&] { return !isMapped(probe, child); }),
          "the surface stayed mapped after setVisible(false)");

    check(!embedded.view->isVisible());

    embedded.view->setVisible(true);

    check(embedded.pump.pumpUntil([&] { return isMapped(probe, child); }),
          "the surface never came back after setVisible(true)");

    // The id is the same one: hiding a surface does not destroy it.
    check(embedded.id() == child);
};

auto tPresentingViewGetsAChildWindow =
    test("EmbeddedView/aPresentingViewGetsASurfaceInsideTheHost") = []
{
    if (!x11DisplaySelected())
        return;

    // The subview goes after the surface it will be inside, so it is the
    // first of the two to go away.
    auto embedded = EmbeddedHost {400, 300};
    auto presenter = PresentingView {};

    presenter.setBounds({40.f, 30.f, 200.f, 150.f});
    embedded.content.addSubview(presenter);

    check(embedded.pump.pumpUntil([&] { return presenter.available > 0; }),
          "a view inside the surface never got a child window");

    if (!checkArrived(presenter.hasSurface()))
        return;

    auto* probe = embedded.connection.connection;

    // Waited for rather than read once: the window was asked for on eacp's
    // connection and is being asked about on the test's, and nothing orders
    // one client's request against another's.
    const auto child = embedded.id();

    check(embedded.pump.pumpUntil(
              [&] { return parentOf(probe, presenter.id()) == child; }),
          "the presenting view's window is not inside the embedded surface");

    const auto geometry = geometryOf(probe, presenter.id());

    check(geometry.width == 200);
    check(geometry.height == 150);

    check(presenter.record.pixelWidth == 200);
    check(presenter.record.pixelHeight == 150);
};

// What a host does when it closes a plugin's window: the surface goes while
// everything inside it is still live.
auto tTeardownWithAPresenterInside =
    test("EmbeddedView/destroyingItWithAPresentingViewInsideIsClean") = []
{
    if (!x11DisplaySelected())
        return;

    auto embedded = EmbeddedHost {400, 300};
    auto presenter = PresentingView {};

    embedded.content.addSubview(presenter);
    presenter.setBounds({0.f, 0.f, 400.f, 300.f});

    check(embedded.pump.pumpUntil([&] { return presenter.available > 0; }));

    auto* probe = embedded.connection.connection;
    const auto child = embedded.id();
    const auto presented = presenter.id();

    embedded.view.reset();

    check(presenter.lost == 1, "onLost did not fire as the surface went away");
    check(!presenter.hasSurface());

    check(embedded.pump.pumpUntil([&] { return !geometryOf(probe, child).found; }),
          "the surface's window outlived the EmbeddedView");
    check(!geometryOf(probe, presented).found);

    // And the host's own window is untouched.
    check(embedded.host.isUp());
};

// The other way a surface ends: the host destroys the window it handed over,
// and the server destroys everything inside it - our child, and every
// presenting view's window under it. Nothing of ours may then ask the server
// to destroy those again, which was one BadWindow logged per presenting view.
auto tHostDestroyingItsWindowIsClean =
    test("EmbeddedView/theHostDestroyingItsWindowIsClean") = []
{
    if (!x11DisplaySelected())
        return;

    auto embedded = EmbeddedHost {400, 300};
    auto first = PresentingView {};
    auto second = PresentingView {};

    embedded.content.addSubview(first);
    embedded.content.addSubview(second);

    first.setBounds({0.f, 0.f, 200.f, 300.f});
    second.setBounds({200.f, 0.f, 200.f, 300.f});

    check(embedded.pump.pumpUntil(
        [&] { return first.available > 0 && second.available > 0; }));

    auto log = LogCapture {};

    embedded.host.destroyNow();

    check(embedded.pump.pumpUntil([&] { return first.lost > 0 && second.lost > 0; }),
          "the view surfaces were never told their windows had gone");

    check(!first.hasSurface());
    check(!second.hasSurface());
    check(embedded.id() == XCB_NONE,
          "the surface still reports a window the server has destroyed");

    // And everything still answers, on the surface a headless build has.
    embedded.view->setBounds({0.f, 0.f, 100.f, 100.f});
    embedded.view->setVisible(false);
    embedded.view->setVisible(true);

    embedded.pump.pumpFor(Time::MS {100});

    // DestroyWindow specifically, rather than any error at all: a request of
    // ours already on its way to the server when another client destroyed the
    // window it names is answered with an error whatever we do, and that race
    // is the host's timing. Asking for a window the server has already reaped
    // to be destroyed is ours, and there must be none of it.
    check(!Strings::contains(log.read(), "from request 4."),
          "a window the server had already destroyed was destroyed again");
};

// A pacing timer is a thread, and a plugin is dlclosed the moment its UI is
// destroyed: one still ticking is a timer firing into unmapped code.
auto tPacerLeavesNoThreadBehind =
    test("EmbeddedView/aPacedViewLeavesNoThreadBehindWhenItGoes") = []
{
    if (!x11DisplaySelected())
        return;

    auto embedded = EmbeddedHost {400, 300};

    const auto idle = threadCount();

    {
        auto presenter = PresentingView {};

        embedded.content.addSubview(presenter);
        presenter.setBounds({0.f, 0.f, 400.f, 300.f});

        check(embedded.pump.pumpUntil([&] { return presenter.available > 0; }));

        // What a GPUView asks for on every frame it presents.
        presenter.record.requestFrameCallback();

        check(embedded.pump.pumpUntil([&] { return threadCount() > idle; }),
              "nothing was pacing the view that asked for a frame");

        presenter.record.requestFrameCallback();
    }

    // No pump in between, which is exactly what a host gives a plugin between
    // close() and dlclose(). The thread was joined before the view's destructor
    // returned, but the kernel lists a just-exited thread under /proc for a
    // moment longer, and a loaded machine stretches that moment.
    check(threadCountSettlesTo(idle),
          "a pacing thread outlived the last presenting view");
};

auto tSetContentViewTwice =
    test("EmbeddedView/setContentViewAgainMovesTheSurfacesContent") = []
{
    if (!x11DisplaySelected())
        return;

    auto embedded = EmbeddedHost {400, 300};
    auto presenter = PresentingView {};
    auto second = RecordingView {};

    embedded.content.addSubview(presenter);
    presenter.setBounds({0.f, 0.f, 200.f, 150.f});

    check(embedded.pump.pumpUntil([&] { return presenter.available > 0; }));

    const auto host = embedded.host.geometry();

    embedded.view->setContentView(second);

    check(second.getBounds().w == (float) host.width,
          "the new content view was not laid out in the surface");
    check(second.getBounds().h == (float) host.height);

    // The tree that is no longer the surface's keeps no window of its own.
    check(presenter.lost == 1, "the old content view kept its child window");
    check(!presenter.hasSurface());

    embedded.pump.pumpFor(Time::MS {100});

    check(embedded.isUp(), "the surface itself went away with its content");
};

// Several surfaces in one window is the other kind of host the header names -
// and on X11 nothing about the first one makes the second any different.
auto tTwoSurfacesInOneHost = test("EmbeddedView/twoSurfacesShareOneHostWindow") = []
{
    if (!x11DisplaySelected())
        return;

    auto embedded = EmbeddedHost {600, 400};
    auto secondContent = RecordingView {};

    auto* probe = embedded.connection.connection;
    const auto hostId = embedded.host.window;

    auto second = std::optional<EmbeddedView> {
        std::in_place, reinterpret_cast<void*>((uintptr_t) hostId)};

    second->setContentView(secondContent);

    const auto secondId = (xcb_window_t) (uintptr_t) second->getHandle();

    if (!checkArrived(secondId != XCB_NONE && secondId != embedded.id(),
                      "the second surface got no window of its own"))
        return;

    // Waited for, like every other question this file asks the server about a
    // window eacp's connection has only just created.
    check(
        embedded.pump.pumpUntil([&] { return parentOf(probe, secondId) == hostId; }),
        "the second surface is not a child of the same host window");

    embedded.host.resizeTo(500, 300);

    check(embedded.pump.pumpUntil(
              [&]
              {
                  const auto host = embedded.host.geometry();
                  const auto first = embedded.childGeometry();
                  const auto other = geometryOf(probe, secondId);

                  return host.found && host.width != 600 && first.width == host.width
                         && other.width == host.width && other.height == host.height;
              }),
          "both surfaces did not follow the host's resize");

    check(secondContent.getBounds().w == embedded.content.getBounds().w);

    // One going away is nothing to the other.
    second.reset();

    embedded.host.resizeTo(420, 260);

    check(embedded.pump.pumpUntil(
              [&]
              {
                  const auto host = embedded.host.geometry();
                  const auto first = embedded.childGeometry();

                  return host.found && host.width != 500 && first.found
                         && first.width == host.width && first.height == host.height;
              }),
          "the surviving surface stopped following the host");

    check(!geometryOf(probe, secondId).found,
          "the destroyed surface left its window behind");
};

auto tClickTakesTheKeyboardFocus =
    test("EmbeddedView/aClickTakesTheKeyboardFocus") = []
{
    if (!x11DisplaySelected())
        return;

    auto embedded = EmbeddedHost {400, 300};

    if (!checkArrived(embedded.id() != XCB_NONE))
        return;

    auto* probe = embedded.connection.connection;
    auto input = FakeInput {probe};

    if (!canDriveTheSeat(probe, input))
        return;

    embedded.host.raise();
    embedded.pump.pumpFor(Time::MS {150});

    const auto origin = rootOriginOf(probe, embedded.id());

    input.moveTo(origin + Point {150.f, 80.f});
    embedded.pump.pumpFor(Time::MS {50});

    input.click(1);

    const auto child = embedded.id();

    check(embedded.pump.pumpUntil([&] { return focusedWindow(probe) == child; }),
          "a click inside the surface did not take the keyboard focus");

    if (!checkArrived(!embedded.content.downs.empty(),
                      "the click never reached the content view"))
        return;

    check(embedded.content.downs.front().pos.x == 150.f);
    check(embedded.content.downs.front().pos.y == 80.f);
};

auto tKeysReachTheContentView =
    test("EmbeddedView/aKeyPressReachesTheContentView") = []
{
    if (!x11DisplaySelected())
        return;

    auto embedded = EmbeddedHost {400, 300};

    if (!checkArrived(embedded.id() != XCB_NONE))
        return;

    auto* probe = embedded.connection.connection;
    auto input = FakeInput {probe};

    if (!canDriveTheSeat(probe, input))
        return;

    embedded.host.raise();
    embedded.pump.pumpFor(Time::MS {150});

    // A host forwards nothing and gives nothing back: the click is the whole
    // of how an embedded surface gets the keyboard (plan.md D6).
    const auto origin = rootOriginOf(probe, embedded.id());

    input.moveTo(origin + Point {100.f, 60.f});
    embedded.pump.pumpFor(Time::MS {50});
    input.click(1);

    const auto child = embedded.id();

    if (!checkArrived(
            embedded.pump.pumpUntil([&] { return focusedWindow(probe) == child; }),
            "the surface never took the keyboard focus"))
        return;

    input.key(KEY_A, true);
    input.key(KEY_A, false);

    embedded.pump.pumpUntil([&] { return !embedded.content.keyUps.empty(); });

    if (!checkArrived(!embedded.content.keyDowns.empty(),
                      "no keyDown reached the content view"))
        return;

    const auto& down = embedded.content.keyDowns.front();

    check(down.keyCode == KeyCode::A);
    check(down.characters == "a");
    check(!down.isRepeat);

    check(!embedded.content.keyUps.empty());
};

// Nothing wraps this: the whole point is that eacp's loop never runs, and
// pumpEventLoop refuses re-entry, so a case inside Apps::run would pump
// nothing at all.
int main(int argc, char* argv[])
{
    // Defaulted, not forced: Scripts/with-xvfb has already set it, and a run
    // by hand on a Wayland desktop should still reach XWayland.
    ::setenv("EACP_WINDOW_SYSTEM", "x11", 0);

    Threads::attachCurrentThreadAsMain();

    return nano::run(argc, argv);
}
