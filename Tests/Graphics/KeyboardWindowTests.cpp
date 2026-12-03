#include "Common.h"

// The window-scoped keyboard queries: every Keyboard overload taking a Window,
// and the Window getters they stand on. Each must link and answer on every
// platform, and a fresh window nobody typed into holds no keys.

using namespace nano;
using namespace eacp::Graphics;

namespace
{
bool keyboardWindowNoModifiers(const ModifierKeys& modifiers)
{
    return !modifiers.shift && !modifiers.control && !modifiers.alt
           && !modifiers.command;
}

bool keyboardWindowSameModifiers(const ModifierKeys& a, const ModifierKeys& b)
{
    return a.shift == b.shift && a.control == b.control && a.alt == b.alt
           && a.command == b.command;
}

const std::uint16_t keyboardWindowSampleKeys[] = {KeyCode::A,
                                                  KeyCode::Z,
                                                  KeyCode::Num0,
                                                  KeyCode::Space,
                                                  KeyCode::Return,
                                                  KeyCode::Escape,
                                                  KeyCode::LeftArrow,
                                                  KeyCode::F1,
                                                  KeyCode::Shift,
                                                  KeyCode::Command,
                                                  KeyCode::Keypad5};
} // namespace

auto tKeyboardWindowFreshWindowHoldsNoModifiers =
    test("KeyboardWindow/freshWindowHoldsNoModifiers") = []
{
    auto window = Window {};

    check(keyboardWindowNoModifiers(Keyboard::getModifiers(window)));
    check(!Keyboard::isShiftPressed(window));
    check(!Keyboard::isControlPressed(window));
    check(!Keyboard::isAltPressed(window));
    check(!Keyboard::isCommandPressed(window));
};

auto tKeyboardWindowFreshWindowHoldsNoKeys =
    test("KeyboardWindow/freshWindowHoldsNoKeys") = []
{
    auto window = Window {};

    for (auto keyCode: keyboardWindowSampleKeys)
        check(!Keyboard::isKeyPressed(window, keyCode));
};

auto tKeyboardWindowUnknownKeyIsNeverPressed =
    test("KeyboardWindow/unknownKeyIsNeverPressed") = []
{
    auto window = Window {};

    check(!Keyboard::isKeyPressed(window, KeyCode::Unknown));
};

auto tKeyboardWindowGettersAgreeWithModifiers =
    test("KeyboardWindow/gettersAgreeWithModifiers") = []
{
    auto window = Window {};
    auto modifiers = Keyboard::getModifiers(window);

    check(Keyboard::isShiftPressed(window) == modifiers.shift);
    check(Keyboard::isControlPressed(window) == modifiers.control);
    check(Keyboard::isAltPressed(window) == modifiers.alt);
    check(Keyboard::isCommandPressed(window) == modifiers.command);
};

auto tKeyboardWindowMatchesTheWindowsOwnState =
    test("KeyboardWindow/matchesTheWindowsOwnState") = []
{
    auto window = Window {};

    check(keyboardWindowSameModifiers(Keyboard::getModifiers(window),
                                      window.getModifiers()));
};

auto tKeyboardWindowWindowGettersAgreeWithModifiers =
    test("KeyboardWindow/windowGettersAgreeWithModifiers") = []
{
    auto window = Window {};
    auto modifiers = window.getModifiers();

    check(keyboardWindowNoModifiers(modifiers));
    check(window.isShiftPressed() == modifiers.shift);
    check(window.isControlPressed() == modifiers.control);
    check(window.isAltPressed() == modifiers.alt);
    check(window.isCommandPressed() == modifiers.command);
};

auto tKeyboardWindowGlobalGettersAgreeWithModifiers =
    test("KeyboardWindow/globalGettersAgreeWithModifiers") = []
{
    auto modifiers = Keyboard::getModifiers();

    check(keyboardWindowNoModifiers(modifiers));
    check(Keyboard::isShiftPressed() == modifiers.shift);
    check(Keyboard::isControlPressed() == modifiers.control);
    check(Keyboard::isAltPressed() == modifiers.alt);
    check(Keyboard::isCommandPressed() == modifiers.command);
};
