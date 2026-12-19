#pragma once

#include "GameInputQueue.h"
#include "../Window/WindowInput.h"

#include <string_view>

namespace eacp::Graphics
{

struct GameInputBackend;
class Window;

enum class GameInputSource
{
    Automatic,
    WindowEvents
};

// Counts input only while the window has key focus. Construct on the main
// thread; the window must outlive it.
class GameInput : WindowInputListener
{
public:
    explicit GameInput(Window& windowToUse,
                       GameInputSource source = GameInputSource::Automatic);
    ~GameInput() override;

    GameInput(const GameInput&) = delete;
    GameInput& operator=(const GameInput&) = delete;

    // Once a frame. The reference stays valid until the next call.
    const GameInputFrame& snapshot();

    std::string_view backendName() const;

    static double now();

private:
    void windowKeyEvent(const KeyEvent& event) override;
    void windowMouseEvent(const MouseEvent& event) override;
    void windowActivationChanged(bool isKey) override;

    bool backendOwnsKeys() const;
    bool backendOwnsMouse() const;

    Window& window;
    GameInputQueue queue;
    std::atomic<bool> active {false};
    std::unique_ptr<GameInputBackend> backend;
};

} // namespace eacp::Graphics
