#pragma once

#include <cstdint>
#include <initializer_list>

namespace eacp::Graphics
{

// UIKit's names: LandscapeLeft has the device turned clockwise from portrait.
enum class InterfaceOrientation
{
    Portrait,
    PortraitUpsideDown,
    LandscapeLeft,
    LandscapeRight
};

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

    // The overlap with the app's declared set, or the app's set when there is
    // none or this is empty.
    InterfaceOrientations within(InterfaceOrientations allowedByApp) const;

    bool operator==(const InterfaceOrientations& other) const;

private:
    std::uint8_t bits = 0;
};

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

// Which system-chrome calls on Window change the screen. The others still keep
// their value.
struct SystemChromeSupport
{
    bool statusBar = false;
    bool homeIndicator = false;
    bool systemGestureEdges = false;
    bool orientationLock = false;
};

SystemChromeSupport getSystemChromeSupport();

} // namespace eacp::Graphics
