#include "GameInputBackend.h"
#include "WebGamepad-Web.h"
#include "../Helpers/AnimationFrame-Web.h"

#include <eacp/Core/Utils/Logging.h>

#include <string>

namespace eacp::Graphics
{
namespace
{
bool webHasGamepadApi()
{
    return emscripten_sample_gamepad_data() == EMSCRIPTEN_RESULT_SUCCESS;
}

// One index of navigator.getGamepads(), as the last poll saw it.
struct WebGamepadSlot
{
    int id = -1;
    std::string name;

    bool isConnected() const { return id >= 0; }
};

// The Gamepad API is poll-only and the page has one thread, so each frame
// reads every pad and pushes its whole state, while the window is key; the
// queue keeps only the changes. A pad shows up once it has been touched since
// the page loaded, which is when the browser first lists it.
struct WebGameInputBackend final : GameInputBackend
{
    WebGameInputBackend(GameInputQueue& queueToUse,
                        const std::atomic<bool>& isActive)
        : queue(queueToUse)
        , active(isActive)
    {
        requestNextPoll();
    }

    bool ownsKeys() const override { return false; }
    bool ownsMouse() const override { return false; }

    void resumed() override { poll(); }

    void requestNextPoll()
    {
        frame.request(
            [this]
            {
                poll();
                requestNextPoll();
            });
    }

    void poll()
    {
        if (emscripten_sample_gamepad_data() != EMSCRIPTEN_RESULT_SUCCESS)
            return;

        const auto count = emscripten_get_num_gamepads();

        if (slots.size() < count)
            slots.resize(count);

        const auto time = GameInputQueue::now();

        for (auto index = 0; index < slots.size(); ++index)
            update(index, time);
    }

    void update(int index, double time)
    {
        auto& slot = slots[index];
        auto pad = EmscriptenGamepadEvent {};
        const auto present =
            emscripten_get_gamepad_status(index, &pad) == EMSCRIPTEN_RESULT_SUCCESS
            && pad.connected && isWebStandardGamepad(pad);

        if (slot.isConnected() && (!present || slot.name != pad.id))
            detach(slot, index, time);

        if (!present)
            return;

        if (!slot.isConnected())
            attach(slot, index, pad, time);

        if (active.load())
            pushWebGamepadState(queue, slot.id, webGamepadState(pad), time);
    }

    void attach(WebGamepadSlot& slot,
                int index,
                const EmscriptenGamepadEvent& pad,
                double time)
    {
        slot.id = nextGamepadId++;
        slot.name = pad.id;

        const auto family = webGamepadFamily(slot.name);
        queue.gamepadConnected(slot.id, family, -1, time);

        LOG("GameInput: gamepad ",
            slot.id,
            " connected: ",
            slot.name,
            ", index ",
            index,
            ", family ",
            (int) family);
    }

    void detach(WebGamepadSlot& slot, int index, double time)
    {
        LOG("GameInput: gamepad ", slot.id, " disconnected: index ", index);

        queue.gamepadDisconnected(slot.id, time);
        slot = {};
    }

    GameInputQueue& queue;
    const std::atomic<bool>& active;
    Vector<WebGamepadSlot> slots;
    int nextGamepadId = 0;
    AnimationFrame frame;
};
} // namespace

std::unique_ptr<GameInputBackend>
    makeGameInputBackend(GameInputQueue& queue, const std::atomic<bool>& active)
{
    if (!webHasGamepadApi())
        return nullptr;

    return std::make_unique<WebGameInputBackend>(queue, active);
}
} // namespace eacp::Graphics
