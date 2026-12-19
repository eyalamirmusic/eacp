#pragma once

#include "PointerTrackers.h"

#include <xkbcommon/xkbcommon.h>

#include <memory>
#include <span>

// Keycodes here are evdev: an X11 keycode less 8.

namespace eacp::Threads
{
class Timer;
}

namespace eacp::Graphics
{
// Seconds from an arbitrary origin.
double linuxTimestamp(uint32_t milliseconds);

MouseButton linuxButtonFromEvdev(uint32_t code);

// Most likely name first.
std::span<const char* const> linuxCursorNames(MouseCursor::Shape cursor);

class XkbKeyboardState
{
public:
    XkbKeyboardState();
    ~XkbKeyboardState();

    XkbKeyboardState(const XkbKeyboardState&) = delete;
    XkbKeyboardState& operator=(const XkbKeyboardState&) = delete;

    constexpr xkb_context* getContext() const { return context; }

    // Both replace the keymap; false keeps the last one.
    bool setKeymapFromText(const char* text);
    bool setKeymap(xkb_keymap* newKeymap);

    void setModifiers(uint32_t depressed,
                      uint32_t latched,
                      uint32_t locked,
                      uint32_t group);

    ModifierKeys getModifiers() const;

    bool keyRepeats(uint32_t evdevCode) const;

    std::string textForKey(uint32_t evdevCode) const;
    std::string plainTextForKey(uint32_t evdevCode) const;

    void setPressed(uint32_t evdevCode, bool pressed);
    void clearPressed();

    bool isPressed(uint32_t evdevCode) const;
    Vector<uint32_t> getPressedCodes() const;

private:
    void releaseKeymap();

    xkb_context* context = nullptr;
    xkb_keymap* keymap = nullptr;
    xkb_state* state = nullptr;
    xkb_state* plainState = nullptr;

    Vector<uint32_t> pressedCodes;
};

class KeyRepeat
{
public:
    KeyRepeat();
    ~KeyRepeat();

    KeyRepeat(const KeyRepeat&) = delete;
    KeyRepeat& operator=(const KeyRepeat&) = delete;

    // A rate of 0 or less turns repeat off.
    void setRate(int rateHz, Time::MS delay);

    void start(uint32_t evdevCode);
    void stop();

    // Stops only if `evdevCode` is the repeating key.
    void stopFor(uint32_t evdevCode);

    std::function<void(uint32_t)> onRepeat = [](uint32_t) {};

private:
    struct Pending;

    int rateHz = 0;
    Time::MS delay {0};
    uint64_t generation = 0;
    std::unique_ptr<Pending> pending;
};
} // namespace eacp::Graphics
