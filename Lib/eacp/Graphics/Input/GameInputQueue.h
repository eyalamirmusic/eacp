#pragma once

#include "../Primitives/Primitives.h"

#include <atomic>
#include <bitset>
#include <memory>

namespace eacp::Graphics
{

enum class MouseButton;

enum class InputEventType : uint8_t
{
    KeyDown,
    KeyUp,
    MouseDown,
    MouseUp,
    MouseMove,
    GamepadConnected,
    GamepadDisconnected,
    GamepadDown,
    GamepadUp
};

// Named by position: South is A on Xbox, cross on PlayStation, B on Nintendo.
enum class GamepadButton : uint8_t
{
    South,
    East,
    West,
    North,
    LeftShoulder,
    RightShoulder,
    LeftStick,
    RightStick,
    Start,
    Back,
    Home,
    DpadUp,
    DpadDown,
    DpadLeft,
    DpadRight,
    Count
};

// Sticks run -1..1 with y up, triggers 0..1, with no deadzone applied.
enum class GamepadAxis : uint8_t
{
    LeftX,
    LeftY,
    RightX,
    RightY,
    LeftTrigger,
    RightTrigger,
    Count
};

enum class GamepadFamily : uint8_t
{
    Generic,
    Xbox,
    PlayStation,
    Nintendo
};

// Stamped on GameInputQueue::now()'s clock when it reached the process.
struct InputEvent
{
    InputEventType type = InputEventType::KeyDown;

    // A KeyCode, MouseButton or GamepadButton by type; a GamepadFamily for
    // GamepadConnected.
    uint16_t code = 0;

    // MouseMove only: unaccelerated device movement, y down.
    Point delta;

    double timestamp = 0.0;

    int gamepad = -1;

    constexpr bool isKey() const
    {
        return type == InputEventType::KeyDown || type == InputEventType::KeyUp;
    }

    constexpr bool isGamepad() const { return gamepad >= 0; }
};

class GamepadState
{
public:
    static constexpr int buttonCount = (int) GamepadButton::Count;
    static constexpr int axisCount = (int) GamepadAxis::Count;

    // Stable while the controller stays connected; not reused after.
    constexpr int id() const { return gamepadId; }

    // From 0, or -1 when the platform shows none.
    constexpr int playerIndex() const { return player; }

    constexpr GamepadFamily family() const { return kind; }

    constexpr bool isDown(GamepadButton button) const
    {
        return inRange(button) && buttonsDown[(size_t) button];
    }

    constexpr bool wasPressed(GamepadButton button) const
    {
        return inRange(button) && buttonsPressed[(size_t) button];
    }

    constexpr bool wasReleased(GamepadButton button) const
    {
        return inRange(button) && buttonsReleased[(size_t) button];
    }

    constexpr float axis(GamepadAxis which) const
    {
        return (int) which < axisCount ? axes[(int) which] : 0.0f;
    }

    Point leftStick() const;
    Point rightStick() const;

private:
    friend class GameInputFrame;
    friend class GameInputQueue;

    static constexpr bool inRange(GamepadButton button)
    {
        return (int) button < buttonCount;
    }

    std::bitset<buttonCount> buttonsDown;
    std::bitset<buttonCount> buttonsPressed;
    std::bitset<buttonCount> buttonsReleased;
    Array<float, axisCount> axes {};
    int gamepadId = -1;
    int player = -1;
    GamepadFamily kind = GamepadFamily::Generic;
};

// A key pressed and released within one frame is both wasPressed and
// wasReleased, and not isDown.
class GameInputFrame
{
public:
    static constexpr int keyCount = 128;
    static constexpr int buttonCount = 4;
    static constexpr int maxGamepads = 8;

    constexpr bool isDown(uint16_t key) const
    {
        return inRange(key) && keysDown[key];
    }

    constexpr bool wasPressed(uint16_t key) const
    {
        return inRange(key) && keysPressed[key];
    }

    constexpr bool wasReleased(uint16_t key) const
    {
        return inRange(key) && keysReleased[key];
    }

    constexpr bool isMouseDown(MouseButton button) const
    {
        return buttonsDown[(size_t) button];
    }

    constexpr bool wasMousePressed(MouseButton button) const
    {
        return buttonsPressed[(size_t) button];
    }

    constexpr bool wasMouseReleased(MouseButton button) const
    {
        return buttonsReleased[(size_t) button];
    }

    // Summed since the previous snapshot.
    constexpr Point mouseDelta() const { return delta; }

    // In the order they connected.
    constexpr const Vector<GamepadState>& gamepads() const { return pads; }

    constexpr bool gamepadsChanged() const { return padsChanged; }

    constexpr const Vector<InputEvent>& events() const { return frameEvents; }

    // On GameInputQueue::now()'s clock.
    constexpr double time() const { return snapshotTime; }

    // 0 when events() is empty.
    constexpr double newestEventTime() const { return newestTime; }

    // The held state is still right, but some edges and events are missing.
    constexpr bool droppedEvents() const { return dropped; }

private:
    friend class GameInputQueue;

    static constexpr bool inRange(uint16_t key) { return key < keyCount; }

    GamepadState* findGamepad(int id);

    std::bitset<keyCount> keysDown;
    std::bitset<keyCount> keysPressed;
    std::bitset<keyCount> keysReleased;
    std::bitset<buttonCount> buttonsDown;
    std::bitset<buttonCount> buttonsPressed;
    std::bitset<buttonCount> buttonsReleased;
    Point delta;
    Vector<GamepadState> pads;
    Vector<InputEvent> frameEvents;
    double snapshotTime = 0.0;
    double newestTime = 0.0;
    bool padsChanged = false;
    bool dropped = false;
};

// Any number of producer threads, one consumer; lock-free and allocation-free
// after construction. A full ring drops the newest event.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif
class GameInputQueue
{
public:
    static constexpr int defaultCapacity = 1024;

    explicit GameInputQueue(int capacity = defaultCapacity);

    // Any thread. Pressing a held key or releasing an unheld one is ignored.
    void keyChanged(uint16_t key, bool down, double time);
    void mouseButtonChanged(MouseButton button, bool down, double time);
    void mouseMoved(Point delta, double time);

    // Any thread. `id` >= 0 is the producer's own, not reused while connected;
    // pads beyond GameInputFrame::maxGamepads are ignored.
    void
        gamepadConnected(int id, GamepadFamily family, int playerIndex, double time);
    void gamepadDisconnected(int id, double time);
    void gamepadButtonChanged(int id, GamepadButton button, bool down, double time);
    void gamepadAxisChanged(int id, GamepadAxis axis, float value);

    // Gamepads stay connected, with their axes zeroed.
    void releaseAll(double time);

    // One consumer thread. The reference stays valid until the next call.
    const GameInputFrame& snapshot(double now);

    // Seconds on std::chrono::steady_clock, the clock FrameTime uses.
    static double now();

private:
    struct Slot
    {
        std::atomic<std::size_t> sequence {0};
        InputEvent event;
    };

    struct GamepadSlot
    {
        std::atomic<int> id {-1};
        std::atomic<bool> connected {false};
        std::atomic<GamepadFamily> family {GamepadFamily::Generic};
        std::atomic<int> playerIndex {-1};
        Array<std::atomic<bool>, GamepadState::buttonCount> buttonsHeld;
        Array<std::atomic<float>, GamepadState::axisCount> axes;
    };

    void enqueue(const InputEvent& event);
    bool push(const InputEvent& event);
    bool pop(InputEvent& event);
    void apply(const InputEvent& event);
    void applyGamepad(const InputEvent& event, bool& accepted);
    void reconcile(double now);
    void reconcileGamepads(double now);
    Point takeLostDelta();

    GamepadSlot* findGamepad(int id);
    GamepadSlot* claimGamepad(int id);
    void releaseGamepad(GamepadSlot& slot, int id, double time);

    std::unique_ptr<Slot[]> slots;
    std::size_t capacity = 0;
    std::size_t mask = 0;

    alignas(64) std::atomic<std::size_t> writePosition {0};
    alignas(64) std::atomic<std::size_t> readPosition {0};

    Array<std::atomic<bool>, GameInputFrame::keyCount> keysHeld;
    Array<std::atomic<bool>, GameInputFrame::buttonCount> buttonsHeld;
    Array<GamepadSlot, GameInputFrame::maxGamepads> gamepadSlots;
    std::atomic<bool> overflowed {false};
    std::atomic<float> lostDeltaX {0.0f};
    std::atomic<float> lostDeltaY {0.0f};

    GameInputFrame frame;
};
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

} // namespace eacp::Graphics
