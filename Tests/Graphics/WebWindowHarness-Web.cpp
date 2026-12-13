#include <eacp/Core/App/Clipboard.h>
#include <eacp/Core/Maths/Maths.h>
#include <eacp/Graphics/Graphics.h>
#include <eacp/Graphics/View/View-Linux.h>

#include <emscripten/emscripten.h>

#include <cmath>
#include <optional>

// A window on a real <canvas> in a page, driven by DOM events the harness
// dispatches on it: the canvas, its sizes and cursor, the pointer, wheel and
// key events a view receives, two presenting views' Kind::Web surfaces - a
// canvas each over the window's, placed, sized, stacked and removed with their
// views - and their frames, and the DisplayLink. Under node there is no page, and the same
// window must come up headless: laid out, never shown. Exits 0 when every
// check held.

using namespace eacp;
using namespace eacp::Graphics;

// What the page's devicePixelRatio watch calls on a zoom or a display change.
extern "C" void eacp_web_window_scale_changed(double ratio);

// What a view surface's placeAbove restacks its canvas with.
extern "C" void eacp_web_view_canvas_place_above(int id,
                                                 const char* selector,
                                                 const char* sibling);

namespace
{
// clang-format off
EM_JS(int, harnessHasDom, (), {
    return typeof document !== 'undefined' ? 1 : 0;
});

EM_JS(double, harnessDevicePixelRatio, (), {
    return typeof devicePixelRatio === 'number' ? devicePixelRatio : 1;
});

EM_JS(int, harnessCanvasAttribute, (const char* selector, int which), {
    const canvas = document.querySelector(UTF8ToString(selector));
    if (!(canvas instanceof HTMLCanvasElement)) return -1;
    switch (which) {
        case 0: return canvas.width;
        case 1: return canvas.height;
        case 2: return parseInt(canvas.style.width);
        case 3: return parseInt(canvas.style.height);
        case 4: return canvas.style.display === 'none' ? 0 : 1;
        default: return -1;
    }
});

EM_JS(int, harnessCanvasCursorIs, (const char* selector, const char* cursor), {
    const canvas = document.querySelector(UTF8ToString(selector));
    return canvas && canvas.style.cursor === UTF8ToString(cursor) ? 1 : 0;
});

EM_JS(int, harnessCanvasExists, (const char* selector), {
    return document.querySelector(UTF8ToString(selector)) ? 1 : 0;
});

// Where a view canvas sits on screen, from the window canvas's top-left, in CSS
// pixels: which 0 is x, 1 is y. NaN when either is missing.
EM_JS(double, harnessOffsetFrom, (const char* selector, const char* window,
                                  int which), {
    const view = document.querySelector(UTF8ToString(selector));
    const canvas = document.querySelector(UTF8ToString(window));
    if (!view || !canvas) return NaN;
    const a = view.getBoundingClientRect();
    const b = canvas.getBoundingClientRect();
    return which === 0 ? a.left - b.left - canvas.clientLeft
                       : a.top - b.top - canvas.clientTop;
});

// Whether `upper` paints over `lower`: both positioned alike, so later in the
// document.
EM_JS(int, harnessIsAbove, (const char* upper, const char* lower), {
    const a = document.querySelector(UTF8ToString(upper));
    const b = document.querySelector(UTF8ToString(lower));
    return a && b && (b.compareDocumentPosition(a) & Node.DOCUMENT_POSITION_FOLLOWING)
        ? 1 : 0;
});

// What the pointer would hit at a point on the window canvas: 1 when it is the
// window canvas, whatever view canvas lies over it. The canvas comes after the
// page's output, so it is scrolled into view first.
EM_JS(int, harnessPointerReachesWindow, (const char* window, double x, double y), {
    const canvas = document.querySelector(UTF8ToString(window));
    canvas.scrollIntoView({block: 'start', inline: 'start'});
    const rect = canvas.getBoundingClientRect();
    return document.elementFromPoint(rect.left + x, rect.top + y) === canvas ? 1 : 0;
});

EM_JS(void, harnessPointerFrom, (const char* selector, const char* type,
                                 double x, double y, int button, int buttons,
                                 int pointerId, int touch, int primary), {
    const canvas = document.querySelector(UTF8ToString(selector));
    const rect = canvas.getBoundingClientRect();
    canvas.dispatchEvent(new PointerEvent(UTF8ToString(type), {
        bubbles: true, cancelable: true, pointerId,
        pointerType: touch ? 'touch' : 'mouse', isPrimary: primary !== 0,
        clientX: rect.left + x, clientY: rect.top + y, button, buttons}));
});

// which: 0 the canvas loses focus, 1 the page's window does, 2 the canvas
// loses pointer 1's capture.
EM_JS(void, harnessTakeAwayPress, (const char* selector, int which), {
    const canvas = document.querySelector(UTF8ToString(selector));
    if (which === 0)
        canvas.dispatchEvent(new FocusEvent('blur'));
    else if (which === 1)
        window.dispatchEvent(new FocusEvent('blur'));
    else
        canvas.dispatchEvent(new PointerEvent('lostpointercapture', {
            pointerId: 1, pointerType: 'mouse', isPrimary: true}));
});

EM_JS(void, harnessWheel, (const char* selector, double x, double y,
                           double deltaY, int deltaMode), {
    const canvas = document.querySelector(UTF8ToString(selector));
    const rect = canvas.getBoundingClientRect();
    canvas.dispatchEvent(new WheelEvent('wheel', {
        bubbles: true, cancelable: true, clientX: rect.left + x,
        clientY: rect.top + y, deltaY, deltaMode}));
});

EM_JS(int, harnessKey, (const char* selector, const char* type, const char* code,
                        const char* key, int shift), {
    const canvas = document.querySelector(UTF8ToString(selector));
    const event = new KeyboardEvent(UTF8ToString(type), {
        bubbles: true, cancelable: true, code: UTF8ToString(code),
        key: UTF8ToString(key), shiftKey: shift !== 0});
    canvas.dispatchEvent(event);
    return event.defaultPrevented ? 1 : 0;
});

EM_JS(int, harnessPasteKey, (const char* selector, const char* type), {
    const canvas = document.querySelector(UTF8ToString(selector));
    const event = new KeyboardEvent(UTF8ToString(type), {
        bubbles: true, cancelable: true, code: 'KeyV', key: 'v', ctrlKey: true});
    canvas.dispatchEvent(event);
    return event.defaultPrevented ? 1 : 0;
});

// The paste event a browser fires as Ctrl+V's default, carrying text.
EM_JS(int, harnessPaste, (const char* selector, const char* text), {
    const canvas = document.querySelector(UTF8ToString(selector));
    const data = new DataTransfer();
    data.setData('text/plain', UTF8ToString(text));
    const event = new ClipboardEvent('paste', {
        bubbles: true, cancelable: true, clipboardData: data});
    canvas.dispatchEvent(event);
    return event.defaultPrevented ? 1 : 0;
});
// clang-format on

// The mouse: pointer 1, and primary, as a browser's mouse always is.
void harnessPointer(const char* selector,
                    const char* type,
                    double x,
                    double y,
                    int button,
                    int buttons)
{
    harnessPointerFrom(selector, type, x, y, button, buttons, 1, 0, 1);
}

void harnessTouch(const char* selector,
                  const char* type,
                  double x,
                  double y,
                  int pointerId,
                  bool primary,
                  bool down)
{
    harnessPointerFrom(
        selector, type, x, y, 0, down ? 1 : 0, pointerId, 1, primary ? 1 : 0);
}

struct ScaleView : View
{
    void backingScaleChanged() override
    {
        ++changes;
        onScaleChanged();
    }

    std::function<void()> onScaleChanged = [] {};
    int changes = 0;
};

struct RecordingView : View
{
    RecordingView() { setHandlesMouseEvents(true); }

    void mouseDown(const MouseEvent& event) override { mice.add(event); }
    void mouseUp(const MouseEvent& event) override { mice.add(event); }
    void mouseDragged(const MouseEvent& event) override { mice.add(event); }
    void mouseMoved(const MouseEvent& event) override { mice.add(event); }
    void mouseWheel(const MouseEvent& event) override { mice.add(event); }

    void keyDown(const KeyEvent& event) override
    {
        keys.add(event);

        if (event.keyCode == KeyCode::V)
        {
            ++pasteKeys;
            clipboardAtPasteKey = Clipboard::getText();
        }
    }

    void keyUp(const KeyEvent& event) override
    {
        keys.add(event);
        passKeyOn();
    }

    std::optional<MouseEvent> last(MouseEventType type) const
    {
        for (auto index = (int) mice.size() - 1; index >= 0; --index)
            if (mice[index].type == type)
                return mice[index];

        return std::nullopt;
    }

    int countSince(int first, MouseEventType type) const
    {
        auto count = 0;

        for (auto index = first; index < (int) mice.size(); ++index)
            if (mice[index].type == type)
                ++count;

        return count;
    }

    Vector<MouseEvent> mice;
    Vector<KeyEvent> keys;
    int pasteKeys = 0;
    std::string clipboardAtPasteKey;
};

struct TouchRecordingView : View
{
    TouchRecordingView() { setHandlesTouchEvents(true); }

    void touchBegan(const TouchEvent& event) override { touches.add(event); }
    void touchMoved(const TouchEvent& event) override { touches.add(event); }
    void touchEnded(const TouchEvent& event) override { touches.add(event); }

    int count(TouchPhase phase) const
    {
        auto counted = 0;

        for (auto& each: touches)
            if (each.phase == phase)
                ++counted;

        return counted;
    }

    Vector<TouchEvent> touches;
};

WindowOptions harnessOptions()
{
    return {.title = "WebWindowHarness", .width = 400, .height = 300};
}
} // namespace

struct WebWindowHarness
{
    WebWindowHarness()
    {
        view.addSubview(group);
        group.addChildren({presenter, second});
        group.setBounds({10.f, 10.f, 300.f, 180.f});
        presenter.setBounds({20.f, 10.f, 100.f, 80.f});
        second.setBounds({150.f, 20.f, 60.f, 40.f});

        auto& record = requestViewSurface(presenter);
        record.onAvailable = [this] { surfaceAvailable(); };
        record.onFrameDone = [this] { ++surfaceFrames; };

        requestViewSurface(second).onAvailable = [this] { surfaceAvailable(); };

        if (harnessHasDom() != 0)
            checkCanvas();
        else
            checkHeadless();

        Threads::callAfter(Time::MS {10000}, [this] { finish("timed out"); });
    }

    void check(bool condition, const char* what)
    {
        Console::print(Strings::concat(condition ? "ok   " : "FAIL ", what));

        if (!condition)
            ++failures;
    }

    void checkHeadless()
    {
        Console::print("no document: the window is headless");

        check(window.getHandle() == nullptr, "a headless window has no canvas");
        check(!window.isVisible(), "a headless window is never shown");
        check(window.getSize().x == 400.f && window.getSize().y == 300.f,
              "a headless window keeps its size");

        window.setSize({320.f, 200.f});
        check(window.getSize().x == 320.f, "a headless window resizes");
        check(view.getBounds().w == 320.f, "the content follows the size");

        startDisplayLink();
    }

    void checkCanvas()
    {
        selector = static_cast<const char*>(window.getHandle());
        auto scale = harnessDevicePixelRatio();

        check(selector != nullptr, "the window has a canvas");

        if (selector == nullptr)
            return finish("no canvas");

        Console::print(Strings::concat("canvas ", selector, " at ", scale, "x"));

        check(window.isVisible(), "the window is shown once it has content");
        check(canvasAttribute(4) == 1, "the canvas is displayed");
        check(canvasAttribute(2) == 400 && canvasAttribute(3) == 300,
              "the canvas's CSS size is the window's");
        check(canvasAttribute(0) == (int) std::lround(400 * scale),
              "the canvas's width is the CSS width times devicePixelRatio");

        checkPointer();
        checkDragIn();
        checkReleaseTheCanvasNeverSees();
        checkSecondFinger();
        checkFingersReachATouchView();
        checkScaleChangeClosingAWindow();
        checkWheel();
        checkKeys();
        checkPaste();
        checkClosingWindowReleasesPress();
        checkClosingWindowReleasesKeys();
        checkCursor();

        window.setSize({320.f, 200.f});
        check(canvasAttribute(2) == 320 && canvasAttribute(3) == 200,
              "setSize sets the CSS size");
        check(canvasAttribute(0) == (int) std::lround(320 * scale),
              "setSize sets the backing size");
        check(view.getBounds().w == 320.f, "the content follows the size");
    }

    void checkPointer()
    {
        harnessPointer(selector, "pointermove", 50, 40, 0, 0);
        auto moved = view.last(MouseEventType::Moved);
        check(moved && moved->pos.x == 50.f && moved->pos.y == 40.f,
              "a move reaches the view at its position");

        harnessPointer(selector, "pointerdown", 50, 40, 0, 1);
        harnessPointer(selector, "pointerup", 50, 40, 0, 0);
        harnessPointer(selector, "pointerdown", 51, 40, 0, 1);

        auto down = view.last(MouseEventType::Down);
        check(down && down->clickCount == 2, "a quick second press counts 2");

        harnessPointer(selector, "pointermove", 70, 45, 0, 1);
        auto dragged = view.last(MouseEventType::Dragged);
        check(dragged && dragged->delta.x == 19.f && dragged->delta.y == 5.f,
              "a move with the button held is a drag with its delta");

        harnessPointer(selector, "pointerup", 70, 45, 0, 0);
        auto up = view.last(MouseEventType::Up);
        check(up && up->button == MouseButton::Left && up->downPos.x == 51.f,
              "the release carries the press's position");

        harnessPointer(selector, "pointerdown", 20, 20, 2, 2);
        down = view.last(MouseEventType::Down);
        check(down && down->button == MouseButton::Right,
              "the right button is Right");
        harnessPointer(selector, "pointerup", 20, 20, 2, 0);
    }

    // A drag that started outside the canvas enters it with the button held
    // and is released over it: no platform reports a press or a release of a
    // drag that was never the window's.
    void checkDragIn()
    {
        auto first = (int) view.mice.size();

        harnessPointer(selector, "pointerenter", 200, 150, 0, 1);
        harnessPointer(selector, "pointermove", 210, 150, 0, 1);
        harnessPointer(selector, "pointermove", 220, 155, 0, 1);
        harnessPointer(selector, "pointerup", 220, 155, 0, 0);

        check(view.countSince(first, MouseEventType::Down) == 0,
              "a drag entering with the button held is not a press");
        check(view.countSince(first, MouseEventType::Up) == 0,
              "its release over the canvas is not a release");

        harnessPointer(selector, "pointerdown", 220, 155, 0, 1);
        harnessPointer(selector, "pointerup", 220, 155, 0, 0);

        check(view.countSince(first, MouseEventType::Down) == 1
                  && view.countSince(first, MouseEventType::Up) == 1,
              "a press after it is a press and a release");
        harnessPointer(selector, "pointerleave", 220, 155, 0, 0);
    }

    // A press whose release lands where the canvas cannot see it - focus gone,
    // the capture taken away, the pointer back with nothing held - is released
    // where the pointer was last, once.
    bool releasedWhereLastSeen(int which)
    {
        auto first = (int) view.mice.size();
        harnessPointer(selector, "pointerdown", 30, 35, 0, 1);

        if (which == 3)
            harnessPointer(selector, "pointerenter", 60, 65, 0, 0);
        else
            harnessTakeAwayPress(selector, which);

        auto up = view.last(MouseEventType::Up);
        auto expectedX = which == 3 ? 60.f : 30.f;

        harnessPointer(selector, "pointerup", 30, 35, 0, 0);

        return view.countSince(first, MouseEventType::Up) == 1 && up
               && up->pos.x == expectedX;
    }

    void checkReleaseTheCanvasNeverSees()
    {
        check(releasedWhereLastSeen(0), "the canvas losing focus releases a press");
        check(releasedWhereLastSeen(1), "the page losing focus releases a press");
        check(releasedWhereLastSeen(2), "a capture taken away releases a press");
        check(releasedWhereLastSeen(3),
              "a pointer back with nothing held releases a press");
        harnessPointer(selector, "pointerleave", 60, 65, 0, 0);
    }

    // Two fingers over a view that takes no touches: the first down is its
    // mouse; the second neither presses, moves nor releases it.
    void checkSecondFinger()
    {
        auto first = (int) view.mice.size();

        harnessTouch(selector, "pointerdown", 10, 10, 10, true, true);
        harnessTouch(selector, "pointerdown", 100, 100, 11, false, true);
        harnessTouch(selector, "pointermove", 110, 110, 11, false, true);
        harnessTouch(selector, "pointermove", 12, 10, 10, true, true);
        harnessTouch(selector, "pointerup", 110, 110, 11, false, false);
        harnessTouch(selector, "pointermove", 14, 10, 10, true, true);
        harnessTouch(selector, "pointerup", 14, 10, 10, true, false);

        check(view.countSince(first, MouseEventType::Down) == 1,
              "a second finger does not press the pointer");
        check(view.countSince(first, MouseEventType::Up) == 1,
              "lifting the second finger does not release it");

        auto dragsAreTheFirstFinger = true;
        auto drags = 0;

        for (auto index = first; index < (int) view.mice.size(); ++index)
        {
            auto& event = view.mice[index];

            if (event.type != MouseEventType::Dragged)
                continue;

            ++drags;
            dragsAreTheFirstFinger = dragsAreTheFirstFinger && event.fromTouch
                                     && event.delta.x == 2.f && event.delta.y == 0.f;
        }

        check(drags == 2 && dragsAreTheFirstFinger,
              "only the first finger drags, by its own deltas");
    }

    // Two fingers over a view that takes touches: each is a touch of its own,
    // in the view's coordinates, and neither is the mouse.
    void checkFingersReachATouchView()
    {
        auto touchView = TouchRecordingView {};
        touchView.setBounds({320.f, 200.f, 80.f, 100.f});
        view.addSubview(touchView);

        auto firstMouse = (int) view.mice.size();

        harnessTouch(selector, "pointerdown", 340, 220, 20, true, true);
        harnessTouch(selector, "pointerdown", 360, 250, 21, false, true);
        harnessTouch(selector, "pointermove", 365, 255, 21, false, true);
        harnessTouch(selector, "pointerup", 340, 220, 20, true, false);
        harnessTouch(selector, "pointerup", 365, 255, 21, false, false);

        const auto& touches = touchView.touches;

        check(touchView.count(TouchPhase::Began) == 2
                  && touchView.count(TouchPhase::Ended) == 2,
              "each finger begins and ends a touch of its own");
        check(touches.size() == 5 && touches[0].id != touches[1].id,
              "two fingers down are two touch ids");

        auto moved = touches.size() == 5 ? touches[2] : TouchEvent {};

        check(moved.phase == TouchPhase::Moved && moved.id == touches[1].id
                  && moved.pos.x == 45.f && moved.pos.y == 55.f,
              "a finger moves in the touch view's coordinates");
        check(view.countSince(firstMouse, MouseEventType::Down) == 0,
              "a touch a view takes is not the mouse");

        view.removeSubview(touchView);
    }

    // A backingScaleChanged that closes another window: that window is not
    // told of the scale after it is gone.
    void checkScaleChangeClosingAWindow()
    {
        auto scale = harnessDevicePixelRatio();

        auto firstView = ScaleView {};
        auto secondView = ScaleView {};
        auto first =
            std::optional<Window> {std::in_place, firstView, harnessOptions()};
        auto second =
            std::optional<Window> {std::in_place, secondView, harnessOptions()};

        firstView.onScaleChanged = [&] { second.reset(); };
        secondView.onScaleChanged = [&] { first.reset(); };

        eacp_web_window_scale_changed(scale + 1.0);

        check(firstView.changes + secondView.changes == 1,
              "a window closed by another's backingScaleChanged hears no more");

        eacp_web_window_scale_changed(scale);
    }

    void checkWheel()
    {
        harnessWheel(selector, 30, 30, 100, 0);
        auto wheel = view.last(MouseEventType::Wheel);
        check(wheel && wheel->preciseScrolling && wheel->delta.y == -100.f,
              "a pixel wheel is precise points, positive towards the start");

        harnessWheel(selector, 30, 30, 3, 1);
        wheel = view.last(MouseEventType::Wheel);
        check(wheel && !wheel->preciseScrolling && wheel->delta.y == -3.f,
              "a line wheel is notches");
    }

    void checkKeys()
    {
        auto kept = harnessKey(selector, "keydown", "KeyA", "A", 1);
        check(!view.keys.empty() && view.keys.back().keyCode == KeyCode::A,
              "a key reaches the view with its KeyCode");
        check(!view.keys.empty() && view.keys.back().characters == "A",
              "the key carries its text");
        check(kept == 1, "a key the view kept prevents the page's default");
        check(Keyboard::isKeyPressed(KeyCode::A) && Keyboard::isShiftPressed(),
              "the polled state holds the key while it is down");

        kept = harnessKey(selector, "keyup", "KeyA", "A", 1);
        check(kept == 0, "a key the view passed on is left to the page");
        check(!Keyboard::isKeyPressed(KeyCode::A),
              "the polled state lets go on release");
    }

    // Ctrl+V waits for the paste event, which fills the clipboard before the
    // key reaches the view; one with no paste event after it comes a turn
    // later, which finishTicking checks.
    void checkPaste()
    {
        Clipboard::copyText("copied in the app");
        check(Clipboard::getText() == "copied in the app" && Clipboard::hasText(),
              "a copy reads back at once");

        auto kept = harnessPasteKey(selector, "keydown");
        check(view.pasteKeys == 0 && kept == 0,
              "Ctrl+V waits for its paste event, its default left to the page");

        auto taken = harnessPaste(selector, "pasted from the page");
        check(view.pasteKeys == 1, "the paste event lets the key in");
        check(view.clipboardAtPasteKey == "pasted from the page",
              "the key finds the pasted text on the clipboard");
        check(taken == 1, "the window takes the paste");
        harnessPasteKey(selector, "keyup");

        harnessPaste(selector, "pasted with no key");
        check(Clipboard::getText() == "pasted with no key" && view.pasteKeys == 1,
              "a paste with no key waiting fills the clipboard alone");

        harnessPasteKey(selector, "keydown");
        check(view.pasteKeys == 1, "a Ctrl+V with no paste event waits a turn");
    }

    void checkLatePasteKey()
    {
        check(view.pasteKeys == 2
                  && view.clipboardAtPasteKey == "pasted with no key",
              "a Ctrl+V with no paste event arrives a turn later");
        harnessPasteKey(selector, "keyup");
    }

    // A window closed with the mouse held over it: its canvas's listeners go
    // with it, so no release comes, and the pointer must not stay pressed.
    void checkClosingWindowReleasesPress()
    {
        auto otherView = RecordingView {};
        auto other =
            std::optional<Window> {std::in_place, otherView, harnessOptions()};
        auto otherSelector = canvasOf(*other);

        harnessPointer(otherSelector.c_str(), "pointerdown", 40, 40, 0, 1);
        check(otherView.last(MouseEventType::Down).has_value(),
              "a press reaches a second window");
        other.reset();

        auto first = (int) view.mice.size();
        harnessPointer(selector, "pointermove", 200, 150, 0, 0);

        check(view.countSince(first, MouseEventType::Dragged) == 0
                  && view.countSince(first, MouseEventType::Moved) == 1,
              "a window closed mid-press leaves the pointer released");
        harnessPointer(selector, "pointerleave", 200, 150, 0, 0);
    }

    // A window closed with a key held, as one closing itself from Escape is:
    // no key up comes, so the keys it held must not stay down. A window that
    // never had the keyboard leaves what another holds alone.
    void checkClosingWindowReleasesKeys()
    {
        harnessKey(selector, "keydown", "KeyA", "a", 0);

        auto bystanderView = RecordingView {};
        auto bystander =
            std::optional<Window> {std::in_place, bystanderView, harnessOptions()};
        bystander.reset();

        check(Keyboard::isKeyPressed(KeyCode::A),
              "closing a window without the keyboard leaves keys held");
        harnessKey(selector, "keyup", "KeyA", "a", 0);

        auto otherView = RecordingView {};
        auto other =
            std::optional<Window> {std::in_place, otherView, harnessOptions()};
        auto otherSelector = canvasOf(*other);

        harnessKey(otherSelector.c_str(), "keydown", "Escape", "Escape", 1);
        check(Keyboard::isKeyPressed(KeyCode::Escape) && Keyboard::isShiftPressed(),
              "a key held in a second window is down");
        other.reset();

        check(!Keyboard::isKeyPressed(KeyCode::Escape)
                  && !Keyboard::isShiftPressed(),
              "closing the window with the keyboard lets its keys go");
    }

    void checkCursor()
    {
        view.setMouseCursor(MouseCursor::PointingHand);
        harnessPointer(selector, "pointermove", 60, 60, 0, 0);
        check(harnessCanvasCursorIs(selector, "pointer") == 1,
              "the view's cursor is the canvas's CSS cursor");
    }

    // Both presenting views have their surfaces: once each, the first time. A
    // turn later, since the first sync to make them may be a scale change the
    // checks above are still in the middle of.
    void surfaceAvailable()
    {
        if (++available == 2)
            Threads::callAsync([this] { checkSurfacesThenTick(); });
    }

    void checkSurfacesThenTick()
    {
        checkSurfaces();
        checkParentMovesSurfaces();
        checkStacking();
        checkScaleResizesSurfaces();
        checkHidingRemovesSurfaces();

        requestViewSurface(presenter).requestFrameCallback();
        startDisplayLink();
    }

    static std::string surfaceOf(View& presenting)
    {
        auto* surface = requestViewSurface(presenting).handle.surface;
        return surface != nullptr ? std::string(static_cast<const char*>(surface))
                                  : std::string();
    }

    // The canvas a presenting view draws into sits at its origin in the window,
    // at its size in points, with its bounds times the scale as pixels.
    bool surfaceMatches(View& presenting, Point origin)
    {
        auto& record = requestViewSurface(presenting);
        auto canvas = surfaceOf(presenting);
        auto bounds = presenting.getBounds();
        auto scale = record.scale;
        auto pixelWidth = (int) std::lround(bounds.w * scale);
        auto pixelHeight = (int) std::lround(bounds.h * scale);
        auto near = [](double a, float b)
        { return Maths::nearlyEqual(a, (double) b, 0.01); };

        return !canvas.empty() && record.pixelWidth == pixelWidth
               && record.pixelHeight == pixelHeight
               && harnessCanvasAttribute(canvas.c_str(), 0) == pixelWidth
               && harnessCanvasAttribute(canvas.c_str(), 1) == pixelHeight
               && harnessCanvasAttribute(canvas.c_str(), 2) == (int) bounds.w
               && harnessCanvasAttribute(canvas.c_str(), 3) == (int) bounds.h
               && near(harnessOffsetFrom(canvas.c_str(), selector, 0), origin.x)
               && near(harnessOffsetFrom(canvas.c_str(), selector, 1), origin.y);
    }

    void checkSurfaces()
    {
        auto& record = requestViewSurface(presenter);
        auto first = surfaceOf(presenter);
        auto other = surfaceOf(second);

        check(record.handle.kind == NativeSurfaceHandle::Kind::Web
                  && requestViewSurface(second).handle.kind
                         == NativeSurfaceHandle::Kind::Web,
              "a presenting view's surface is Kind::Web");
        check(!first.empty() && first != selector,
              "its surface is a canvas of its own, not the window's");
        check(!other.empty() && other != first,
              "two presenting views get two canvases");
        check(harnessCanvasExists(first.c_str()) == 1
                  && harnessCanvasExists(other.c_str()) == 1,
              "both canvases are in the page");
        check(record.handle.window != 0, "its window id is not zero");
        check(Maths::nearlyEqual(
                  (double) record.scale, harnessDevicePixelRatio(), 0.001),
              "its scale is devicePixelRatio");
        check(surfaceMatches(presenter, {30.f, 20.f}),
              "the first canvas is at its view's bounds, at devicePixelRatio");
        check(surfaceMatches(second, {160.f, 30.f}),
              "the second canvas is at its view's bounds, at devicePixelRatio");
        check(harnessPointerReachesWindow(selector, 50, 40) == 1,
              "the pointer passes through a view canvas to the window's");
    }

    void checkParentMovesSurfaces()
    {
        group.setBounds({25.f, 15.f, 300.f, 180.f});

        check(surfaceMatches(presenter, {45.f, 25.f})
                  && surfaceMatches(second, {175.f, 35.f}),
              "moving the parent moves both canvases");

        presenter.setBounds({20.f, 10.f, 120.f, 90.f});
        check(surfaceMatches(presenter, {45.f, 25.f}),
              "resizing a view resizes its canvas");
    }

    void checkStacking()
    {
        auto first = surfaceOf(presenter);
        auto other = surfaceOf(second);
        auto windowId = (int) requestViewSurface(presenter).handle.window;

        check(harnessIsAbove(other.c_str(), first.c_str()) == 1,
              "a newer canvas starts above the older");

        eacp_web_view_canvas_place_above(windowId, first.c_str(), other.c_str());
        check(harnessIsAbove(first.c_str(), other.c_str()) == 1,
              "placeAbove restacks a canvas above its sibling");

        group.setBounds({10.f, 10.f, 300.f, 180.f});
        check(harnessIsAbove(first.c_str(), other.c_str()) == 1,
              "the order holds through a move");
    }

    void checkScaleResizesSurfaces()
    {
        auto scale = harnessDevicePixelRatio();
        auto resized = 0;
        requestViewSurface(presenter).onResized = [&] { ++resized; };

        eacp_web_window_scale_changed(scale * 2.0);
        check(resized == 1
                  && Maths::nearlyEqual((double) requestViewSurface(presenter).scale,
                                        scale * 2.0,
                                        0.001)
                  && surfaceMatches(presenter, {30.f, 20.f}),
              "a scale change resizes the canvas's pixels and tells the view");

        eacp_web_window_scale_changed(scale);
        requestViewSurface(presenter).onResized = [] {};
        check(surfaceMatches(presenter, {30.f, 20.f}), "and back at the old scale");
    }

    static bool inPage(const std::string& canvas)
    {
        return !canvas.empty() && harnessCanvasExists(canvas.c_str()) == 1;
    }

    void checkHidingRemovesSurfaces()
    {
        auto other = surfaceOf(second);
        second.setVisible(false);

        check(!inPage(other) && !requestViewSurface(second).handle.isValid(),
              "hiding a view removes its canvas");

        second.setVisible(true);
        check(inPage(surfaceOf(second)), "showing it again makes a new one");

        auto first = surfaceOf(presenter);
        other = surfaceOf(second);
        window.setVisible(false);
        check(!inPage(first) && !inPage(other),
              "hiding the window removes its view canvases");

        window.setVisible(true);
        check(surfaceMatches(presenter, {30.f, 20.f})
                  && surfaceMatches(second, {160.f, 30.f}),
              "showing the window brings them back at their bounds");
    }

    void startDisplayLink()
    {
        link.emplace(
            [this]
            {
                if (++ticks == 3)
                    finishTicking();
            });
    }

    void finishTicking()
    {
        check(ticks >= 3, "the DisplayLink ticks");

        if (selector != nullptr)
        {
            checkLatePasteKey();
            check(surfaceFrames == 1, "a frame request is answered once");

            auto copy = std::string(selector);
            closeWindow();
            check(harnessCanvasExists(copy.c_str()) == 0,
                  "a window's own canvas goes with it");
        }

        finish(nullptr);
    }

    void closeWindow()
    {
        auto first = surfaceOf(presenter);
        auto other = surfaceOf(second);

        group.removeSubview(presenter);
        check(!inPage(first) && inPage(other),
              "removing a view removes its canvas alone");

        view.removeSubview(group);
        windowHolder.reset();
        check(!inPage(other), "the window's view canvases go with it");
    }

    std::string canvasOf(Window& other)
    {
        auto* handle = static_cast<const char*>(other.getHandle());
        check(handle != nullptr, "a second window has a canvas");
        return handle != nullptr ? std::string(handle) : std::string(selector);
    }

    int canvasAttribute(int which) const
    {
        return harnessCanvasAttribute(selector, which);
    }

    void finish(const char* reason)
    {
        if (finished)
            return;

        finished = true;
        link.reset();

        if (reason != nullptr)
            check(false, reason);

        Console::print(failures == 0 ? "PASS" : "FAIL");
        Apps::quit(failures == 0 ? 0 : 1);
    }

    RecordingView view;
    View group;
    View presenter;
    View second;
    std::optional<Window> windowHolder {std::in_place, view, harnessOptions()};
    Window& window = *windowHolder;

    const char* selector = nullptr;
    std::optional<Threads::DisplayLink> link;
    int ticks = 0;
    int surfaceFrames = 0;
    int available = 0;
    int failures = 0;
    bool finished = false;
};

int main()
{
    return Apps::run<WebWindowHarness>();
}
