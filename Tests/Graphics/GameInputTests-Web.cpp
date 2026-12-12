#include "Common.h"

#include <eacp/Graphics/Input/WebGamepad-Web.h>

#include <emscripten/emscripten.h>

#include <algorithm>
#include <functional>
#include <string_view>

// GameInputTests.cpp covers the queue and the window feed; this covers the
// Gamepad API backend: the standard mapping and the family read from
// Gamepad.id, with no pad, and then the whole path through a stand-in
// navigator.getGamepads(), which node does not have.

using namespace nano;
using namespace eacp::Graphics;

// clang-format off
EM_JS_DEPS(gameInputWebTests, "$UTF8ToString");

EM_JS(void, gameInputWebInstallFakePads, (), {
    globalThis.eacpFakeGamepads = [];
    if (typeof navigator === 'undefined')
        globalThis.navigator = {};
    navigator.getGamepads = () => globalThis.eacpFakeGamepads;
});

EM_JS(void, gameInputWebRemoveFakePads, (), {
    delete navigator.getGamepads;
    delete globalThis.eacpFakeGamepads;
});

EM_JS(void, gameInputWebPlugFakePad,
      (int index, const char* name, const char* mapping), {
    const buttons = [];
    for (let i = 0; i < 17; ++i)
        buttons.push({pressed: false, value: 0});
    globalThis.eacpFakeGamepads[index] = {id: UTF8ToString(name),
        mapping: UTF8ToString(mapping), index, connected: true, timestamp: 0,
        axes: [0, 0, 0, 0], buttons};
});

EM_JS(void, gameInputWebUnplugFakePad, (int index), {
    globalThis.eacpFakeGamepads[index] = null;
});

EM_JS(void, gameInputWebSetFakeButton, (int index, int button, bool pressed), {
    globalThis.eacpFakeGamepads[index].buttons[button] =
        {pressed: !!pressed, value: pressed ? 1 : 0};
});

EM_JS(void, gameInputWebSetFakeAxis, (int index, int axis, double value), {
    globalThis.eacpFakeGamepads[index].axes[axis] = value;
});
// clang-format on

namespace GameInputWebTests
{
constexpr auto standardButtonCount = 17;

EmscriptenGamepadEvent standardPad()
{
    auto pad = EmscriptenGamepadEvent {};
    pad.numButtons = standardButtonCount;
    pad.numAxes = 4;
    pad.connected = true;
    return pad;
}

GamepadButton buttonPressedAt(int index)
{
    auto pad = standardPad();
    pad.digitalButton[index] = true;
    const auto state = webGamepadState(pad);

    for (auto button = 0; button < GamepadState::buttonCount; ++button)
        if (state.buttons[(size_t) button])
            return (GamepadButton) button;

    return GamepadButton::Count;
}

auto tStandardButtons = test("GameInputWeb/theStandardButtonsMapByPosition") = []
{
    using Button = GamepadButton;

    const Button expected[] = {Button::South,
                               Button::East,
                               Button::West,
                               Button::North,
                               Button::LeftShoulder,
                               Button::RightShoulder,
                               Button::Count,
                               Button::Count,
                               Button::Back,
                               Button::Start,
                               Button::LeftStick,
                               Button::RightStick,
                               Button::DpadUp,
                               Button::DpadDown,
                               Button::DpadLeft,
                               Button::DpadRight,
                               Button::Home};

    for (auto index = 0; index < standardButtonCount; ++index)
        check(buttonPressedAt(index) == expected[index]);
};

auto tTriggers = test("GameInputWeb/triggersAreAnalogOrFullyPressed") = []
{
    auto pad = standardPad();
    pad.analogButton[6] = 0.25;
    pad.digitalButton[7] = true;

    const auto state = webGamepadState(pad);
    check(same(state.axes[(int) GamepadAxis::LeftTrigger], 0.25));
    check(same(state.axes[(int) GamepadAxis::RightTrigger], 1.0));
    check(state.buttons.none());
};

auto tSticks = test("GameInputWeb/sticksPointUpAndStayInRange") = []
{
    auto pad = standardPad();
    pad.axis[0] = 0.5;
    pad.axis[1] = -0.75;
    pad.axis[2] = 1.5;
    pad.axis[3] = 0.25;

    const auto state = webGamepadState(pad);
    check(same(state.axes[(int) GamepadAxis::LeftX], 0.5));
    check(same(state.axes[(int) GamepadAxis::LeftY], 0.75));
    check(same(state.axes[(int) GamepadAxis::RightX], 1.0));
    check(same(state.axes[(int) GamepadAxis::RightY], -0.25));
};

auto tShortPad = test("GameInputWeb/whatAPadLacksReadsAsRest") = []
{
    auto pad = EmscriptenGamepadEvent {};
    pad.numButtons = 4;
    pad.numAxes = 2;
    pad.digitalButton[7] = true;
    pad.analogButton[6] = 1.0;
    pad.axis[2] = 1.0;

    const auto state = webGamepadState(pad);
    check(state.buttons.none());

    for (auto axis: state.axes)
        check(axis == 0.0f);
};

auto tOnlyStandard = test("GameInputWeb/onlyTheStandardMappingIsTaken") = []
{
    auto pad = standardPad();
    check(!isWebStandardGamepad(pad));

    std::ranges::copy(std::string_view {"standard"}, pad.mapping);
    check(isWebStandardGamepad(pad));

    std::ranges::copy(std::string_view {"xr-standard"}, pad.mapping);
    check(!isWebStandardGamepad(pad));
};

auto tFamilies = test("GameInputWeb/theFamilyComesFromGamepadId") = []
{
    using Family = GamepadFamily;

    check(webGamepadFamily("Pro Controller (STANDARD GAMEPAD Vendor: 057e "
                           "Product: 2009)")
          == Family::Nintendo);
    check(webGamepadFamily("54c-5c4-Wireless Controller") == Family::PlayStation);
    check(webGamepadFamily("Joy-Con (L/R)") == Family::Nintendo);
    check(webGamepadFamily("USB Gamepad (Vendor: 0079 Product: 0011)")
          == Family::Generic);
    check(webGamepadFamily("") == Family::Generic);
};

auto tDualSenseAndXbox =
    test("GameInputWeb/dualSenseAndXboxPadsAreKnownInEveryBrowser") = []
{
    using Family = GamepadFamily;

    const char* dualSense[] = {
        "DualSense Wireless Controller (STANDARD GAMEPAD Vendor: 054c Product: "
        "0ce6)",
        "54c-ce6-DualSense Wireless Controller",
        "054c-0ce6-DualSense Wireless Controller",
        "DualSense Wireless Controller"};

    const char* xbox[] = {
        "Xbox Wireless Controller (STANDARD GAMEPAD Vendor: 045e Product: 0b13)",
        "Xbox 360 Controller (XInput STANDARD GAMEPAD)",
        "45e-b13-Xbox Wireless Controller",
        "045e-0b13-Xbox Wireless Controller",
        "Xbox Wireless Controller"};

    for (auto* id: dualSense)
        check(webGamepadFamily(id) == Family::PlayStation, id);

    for (auto* id: xbox)
        check(webGamepadFamily(id) == Family::Xbox, id);
};

bool padsReach(GameInput& input,
               const std::function<bool(const GameInputFrame&)>& condition)
{
    return eacp::Threads::runEventLoopUntil([&]
                                            { return condition(input.snapshot()); },
                                            eacp::Time::MS {2000},
                                            eacp::Time::MS {5});
}

const GamepadState* onlyPad(const GameInputFrame& frame)
{
    return frame.gamepads().size() == 1 ? &frame.gamepads()[0] : nullptr;
}

bool southHeldAndLeftStickUp(const GameInputFrame& frame)
{
    const auto* pad = onlyPad(frame);
    return pad != nullptr && pad->isDown(GamepadButton::South)
           && same(pad->leftStick().y, 0.5);
}

bool releasedAndAtRest(const GameInputFrame& frame)
{
    const auto* pad = onlyPad(frame);
    return pad != nullptr && !pad->isDown(GamepadButton::South)
           && pad->leftStick().y == 0.0f;
}

bool southPressedAgain(const GameInputFrame& frame)
{
    const auto* pad = onlyPad(frame);
    return pad != nullptr && pad->wasPressed(GamepadButton::South);
}

auto tFakePad =
    test("GameInputWeb/aPadTheBrowserListsComesAndGoesThroughTheSnapshot") = []
{
    gameInputWebInstallFakePads();

    {
        auto window = Window {};
        auto input = GameInput {window};
        window.events.input.activationChanged(true);
        check(input.snapshot().gamepads().empty());

        gameInputWebPlugFakePad(1, "79-11-USB Gamepad", "");
        gameInputWebPlugFakePad(
            0, "Wireless Controller (Vendor: 054c Product: 09cc)", "standard");
        check(
            padsReach(input, [](auto& frame) { return onlyPad(frame) != nullptr; }));

        const auto firstId = onlyPad(input.snapshot())->id();
        check(onlyPad(input.snapshot())->family() == GamepadFamily::PlayStation);

        gameInputWebSetFakeButton(0, 0, true);
        gameInputWebSetFakeAxis(0, 1, -0.5);
        check(padsReach(input, southHeldAndLeftStickUp));

        window.events.input.activationChanged(false);
        check(releasedAndAtRest(input.snapshot()));

        window.events.input.activationChanged(true);
        check(southPressedAgain(input.snapshot()));

        gameInputWebUnplugFakePad(0);
        check(
            padsReach(input, [](auto& frame) { return frame.gamepads().empty(); }));

        gameInputWebPlugFakePad(0, "Xbox Wireless Controller", "standard");
        check(padsReach(input,
                        [&](auto& frame)
                        {
                            const auto* pad = onlyPad(frame);
                            return pad != nullptr && pad->id() != firstId
                                   && pad->family() == GamepadFamily::Xbox;
                        }));
    }

    gameInputWebRemoveFakePads();
};
} // namespace GameInputWebTests
