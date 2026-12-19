#pragma once

#include "GameInputQueue.h"

#include <linux/input-event-codes.h>

#include <bitset>
#include <cstdint>
#include <string>

namespace eacp::Graphics
{

struct EvdevAxisRange
{
    int minimum = 0;
    int maximum = 0;
};

struct EvdevDeviceInfo
{
    std::bitset<KEY_CNT> keys;
    std::bitset<ABS_CNT> axes;
    std::bitset<INPUT_PROP_CNT> properties;
    Array<EvdevAxisRange, ABS_CNT> ranges {};
    uint16_t vendor = 0;
    uint16_t product = 0;

    // From sysfs ("xpad", "hid-generic"...); empty for a uinput device.
    std::string driver;
};

constexpr auto evdevVendorMicrosoft = uint16_t {0x045e};
constexpr auto evdevVendorSony = uint16_t {0x054c};
constexpr auto evdevVendorNintendo = uint16_t {0x057e};

bool isEvdevGamepad(const EvdevDeviceInfo& info);

GamepadFamily evdevGamepadFamily(const EvdevDeviceInfo& info);

bool evdevFaceButtonsByLabel(const EvdevDeviceInfo& info);

// Sticks to -1..1, triggers to 0..1, no deadzone; a zero-width range reads 0.
float evdevStickValue(int value, EvdevAxisRange range);
float evdevTriggerValue(int value, EvdevAxisRange range);

// Feed every event to apply(), call pushTo() on each SYN_REPORT, and reset()
// then re-read the device after a SYN_DROPPED.
class EvdevGamepad
{
public:
    explicit EvdevGamepad(const EvdevDeviceInfo& info);

    GamepadFamily family() const { return kind; }

    void apply(uint16_t type, uint16_t code, int value);
    void reset();
    void pushTo(GameInputQueue& queue, int id, double time) const;

private:
    enum class AxisRole : uint8_t
    {
        None,
        LeftX,
        LeftY,
        RightX,
        RightY,
        LeftTrigger,
        RightTrigger,
        HatX,
        HatY
    };

    // GamepadButton::Count where the key is not a button.
    GamepadButton buttonFor(uint16_t code) const;

    void applyKey(uint16_t code, bool down);
    void applyAxis(uint16_t code, int value);

    std::bitset<GamepadState::buttonCount> currentButtons() const;

    Array<AxisRole, ABS_CNT> axisRoles {};
    Array<EvdevAxisRange, ABS_CNT> ranges {};
    GamepadFamily kind = GamepadFamily::Generic;
    bool facesByLabel = false;
    bool digitalLeftTrigger = false;
    bool digitalRightTrigger = false;

    std::bitset<GamepadState::buttonCount> keyButtons;
    int hatX = 0;
    int hatY = 0;
    Array<float, GamepadState::axisCount> axes {};
};

} // namespace eacp::Graphics
