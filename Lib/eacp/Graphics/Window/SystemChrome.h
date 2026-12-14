#pragma once

#include <cstdint>
#include <initializer_list>

// What the system draws over and around a full-screen window on a phone or a
// tablet - the status bar, the home indicator and the edge gestures - and the
// ways up the window may be turned. Window holds them (Window::setStatusBar and
// the rest); these are the values it takes.

namespace eacp::Graphics
{

// The four ways up an interface can be, named as UIKit names them: the
// landscapes by where the top of the interface is, so LandscapeLeft has the
// device turned clockwise from portrait, its home button (or the home
// indicator) on the left.
enum class InterfaceOrientation
{
    Portrait,
    PortraitUpsideDown,
    LandscapeLeft,
    LandscapeRight
};

// A set of InterfaceOrientations: the ones a window may be turned to.
// `InterfaceOrientations {InterfaceOrientation::Portrait}` locks to one,
// `InterfaceOrientations::landscape()` to either landscape.
struct InterfaceOrientations
{
    InterfaceOrientations() = default;
    InterfaceOrientations(std::initializer_list<InterfaceOrientation> list);

    static InterfaceOrientations all();
    static InterfaceOrientations allButUpsideDown();
    static InterfaceOrientations portrait();
    static InterfaceOrientations landscape();

    bool contains(InterfaceOrientation orientation) const;
    bool isEmpty() const;

    InterfaceOrientations with(InterfaceOrientation orientation) const;
    InterfaceOrientations intersection(InterfaceOrientations other) const;

    // The orientations the system can be asked for, given the ones the app
    // declares (on iOS, its Info.plist's UISupportedInterfaceOrientations):
    // the overlap of the two. Where there is none, or this set is empty, the
    // app's own, since a window must allow at least one orientation the app
    // does and UIKit raises an exception otherwise.
    InterfaceOrientations within(InterfaceOrientations allowedByApp) const;

    bool operator==(const InterfaceOrientations& other) const;

private:
    std::uint8_t bits = 0;
};

// Screen edges, for the ones whose system gestures a window asks to defer
// (Window::setSystemGestureDeferredEdges).
struct ScreenEdges
{
    static ScreenEdges all();

    bool any() const;

    bool operator==(const ScreenEdges& other) const;

    bool top = false;
    bool left = false;
    bool bottom = false;
    bool right = false;
};

// Which of the Window's system-chrome calls the platform acts on. A call the
// platform does not act on is still safe to make: the window keeps the value,
// and its getter reads it back, but nothing on screen changes.
//
// iOS acts on all four, with two limits on an iPad: an app that can share
// the screen (one without UIRequiresFullScreen in its Info.plist) is turned
// however the user holds it, so orientationLock is false there; and the home
// indicator and edge gestures exist only on a device with no home button.
// Every other platform acts on none of them.
struct SystemChromeSupport
{
    bool statusBar = false;
    bool homeIndicator = false;
    bool systemGestureEdges = false;
    bool orientationLock = false;
};

SystemChromeSupport getSystemChromeSupport();

} // namespace eacp::Graphics
