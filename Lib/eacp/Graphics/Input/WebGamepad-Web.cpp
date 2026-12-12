#include "WebGamepad-Web.h"

#include <eacp/Core/Utils/Strings.h>

#include <algorithm>
#include <optional>

namespace eacp::Graphics
{
namespace
{
constexpr auto webVendorMicrosoft = uint64_t {0x045e};
constexpr auto webVendorSony = uint64_t {0x054c};
constexpr auto webVendorNintendo = uint64_t {0x057e};

constexpr auto webLeftTriggerButton = 6;
constexpr auto webRightTriggerButton = 7;

constexpr GamepadButton webStandardButtons[] = {GamepadButton::South,
                                                GamepadButton::East,
                                                GamepadButton::West,
                                                GamepadButton::North,
                                                GamepadButton::LeftShoulder,
                                                GamepadButton::RightShoulder,
                                                GamepadButton::Count,
                                                GamepadButton::Count,
                                                GamepadButton::Back,
                                                GamepadButton::Start,
                                                GamepadButton::LeftStick,
                                                GamepadButton::RightStick,
                                                GamepadButton::DpadUp,
                                                GamepadButton::DpadDown,
                                                GamepadButton::DpadLeft,
                                                GamepadButton::DpadRight,
                                                GamepadButton::Home};

float webStickValue(const EmscriptenGamepadEvent& pad, int index, float sign)
{
    if (index >= pad.numAxes)
        return 0.0f;

    return std::clamp(sign * (float) pad.axis[index], -1.0f, 1.0f);
}

float webTriggerValue(const EmscriptenGamepadEvent& pad, int index)
{
    if (index >= pad.numButtons)
        return 0.0f;

    const auto pressed = pad.digitalButton[index] ? 1.0f : 0.0f;
    return std::clamp(
        std::max((float) pad.analogButton[index], pressed), 0.0f, 1.0f);
}

std::optional<uint64_t> webChromeVendor(std::string_view lowered)
{
    constexpr auto marker = std::string_view {"vendor: "};
    const auto at = lowered.find(marker);

    if (at == std::string_view::npos)
        return std::nullopt;

    return Strings::parseHex(lowered.substr(at + marker.size(), 4));
}

std::optional<uint64_t> webFirefoxVendor(std::string_view id)
{
    const auto first = id.find('-');
    const auto second =
        first == std::string_view::npos ? first : id.find('-', first + 1);

    if (second == std::string_view::npos || first > 4 || second - first - 1 > 4)
        return std::nullopt;

    if (!Strings::parseHex(id.substr(first + 1, second - first - 1)))
        return std::nullopt;

    return Strings::parseHex(id.substr(0, first));
}

std::optional<GamepadFamily> webFamilyOfVendor(std::optional<uint64_t> vendor)
{
    if (vendor == webVendorMicrosoft)
        return GamepadFamily::Xbox;

    if (vendor == webVendorSony)
        return GamepadFamily::PlayStation;

    if (vendor == webVendorNintendo)
        return GamepadFamily::Nintendo;

    return std::nullopt;
}

bool webNameMentions(std::string_view lowered,
                     std::initializer_list<std::string_view> words)
{
    return std::ranges::any_of(
        words, [&](auto word) { return Strings::contains(lowered, word); });
}

GamepadFamily webFamilyOfName(std::string_view lowered)
{
    if (webNameMentions(lowered, {"xbox", "xinput"}))
        return GamepadFamily::Xbox;

    if (webNameMentions(lowered, {"playstation", "dualshock", "dualsense", "sony"}))
        return GamepadFamily::PlayStation;

    if (webNameMentions(lowered,
                        {"nintendo", "switch", "joy-con", "pro controller"}))
        return GamepadFamily::Nintendo;

    return GamepadFamily::Generic;
}
} // namespace

WebGamepadState webGamepadState(const EmscriptenGamepadEvent& pad)
{
    auto state = WebGamepadState {};
    const auto count = std::min(pad.numButtons, (int) std::size(webStandardButtons));

    for (auto index = 0; index < count; ++index)
    {
        const auto button = webStandardButtons[index];

        if (button != GamepadButton::Count && pad.digitalButton[index])
            state.buttons.set((size_t) button);
    }

    state.axes[(int) GamepadAxis::LeftX] = webStickValue(pad, 0, 1.0f);
    state.axes[(int) GamepadAxis::LeftY] = webStickValue(pad, 1, -1.0f);
    state.axes[(int) GamepadAxis::RightX] = webStickValue(pad, 2, 1.0f);
    state.axes[(int) GamepadAxis::RightY] = webStickValue(pad, 3, -1.0f);
    state.axes[(int) GamepadAxis::LeftTrigger] =
        webTriggerValue(pad, webLeftTriggerButton);
    state.axes[(int) GamepadAxis::RightTrigger] =
        webTriggerValue(pad, webRightTriggerButton);

    return state;
}

bool isWebStandardGamepad(const EmscriptenGamepadEvent& pad)
{
    return std::string_view {pad.mapping} == "standard";
}

GamepadFamily webGamepadFamily(std::string_view id)
{
    const auto lowered = Strings::toLower(id);
    auto vendor = webChromeVendor(lowered);

    if (!vendor)
        vendor = webFirefoxVendor(lowered);

    return webFamilyOfVendor(vendor).value_or(webFamilyOfName(lowered));
}

void pushWebGamepadState(GameInputQueue& queue,
                         int id,
                         const WebGamepadState& state,
                         double time)
{
    for (auto button = 0; button < GamepadState::buttonCount; ++button)
        queue.gamepadButtonChanged(
            id, (GamepadButton) button, state.buttons[(size_t) button], time);

    for (auto axis = 0; axis < GamepadState::axisCount; ++axis)
        queue.gamepadAxisChanged(id, (GamepadAxis) axis, state.axes[axis]);
}
} // namespace eacp::Graphics
