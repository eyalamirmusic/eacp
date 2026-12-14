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
    constexpr InterfaceOrientations() = default;

    constexpr InterfaceOrientations(std::initializer_list<InterfaceOrientation> list)
    {
        for (auto orientation: list)
            bits |= bitFor(orientation);
    }

    static constexpr InterfaceOrientations all()
    {
        return {InterfaceOrientation::Portrait,
                InterfaceOrientation::PortraitUpsideDown,
                InterfaceOrientation::LandscapeLeft,
                InterfaceOrientation::LandscapeRight};
    }

    static constexpr InterfaceOrientations allButUpsideDown()
    {
        return {InterfaceOrientation::Portrait,
                InterfaceOrientation::LandscapeLeft,
                InterfaceOrientation::LandscapeRight};
    }

    static constexpr InterfaceOrientations portrait()
    {
        return {InterfaceOrientation::Portrait};
    }

    static constexpr InterfaceOrientations landscape()
    {
        return {InterfaceOrientation::LandscapeLeft,
                InterfaceOrientation::LandscapeRight};
    }

    constexpr bool contains(InterfaceOrientation orientation) const
    {
        return (bits & bitFor(orientation)) != 0;
    }

    constexpr bool isEmpty() const { return bits == 0; }

    constexpr InterfaceOrientations with(InterfaceOrientation orientation) const
    {
        auto result = *this;
        result.bits |= bitFor(orientation);
        return result;
    }

    constexpr InterfaceOrientations intersection(InterfaceOrientations other) const
    {
        auto result = InterfaceOrientations {};
        result.bits = bits & other.bits;
        return result;
    }

    // The orientations the system can be asked for, given the ones the app
    // declares (on iOS, its Info.plist's UISupportedInterfaceOrientations):
    // the overlap of the two. Where there is none, or this set is empty, the
    // app's own, since a window must allow at least one orientation the app
    // does and UIKit raises an exception otherwise.
    constexpr InterfaceOrientations within(InterfaceOrientations allowedByApp) const
    {
        auto overlap = intersection(allowedByApp);
        return overlap.isEmpty() ? allowedByApp : overlap;
    }

    constexpr bool operator==(const InterfaceOrientations&) const = default;

private:
    static constexpr std::uint8_t bitFor(InterfaceOrientation orientation)
    {
        return (std::uint8_t) (1u << (unsigned) orientation);
    }

    std::uint8_t bits = 0;
};

// Screen edges, for the ones whose system gestures a window asks to defer
// (Window::setSystemGestureDeferredEdges).
struct ScreenEdges
{
    static constexpr ScreenEdges all() { return {true, true, true, true}; }

    constexpr bool any() const { return top || left || bottom || right; }

    constexpr bool operator==(const ScreenEdges&) const = default;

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
