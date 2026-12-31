#pragma once

#include "../Component/KeyEvent.h"
#include "../Component/MouseEvent.h"

#include <eacp/Graphics/View/MouseCursor.h>

#include <Miro/Reflect.h>

#include <concepts>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

// What RemoteView and RemoteViewClient say to each other. See the UI README,
// "What the two processes say".
namespace eacp::UI::RemoteViewProtocol
{
constexpr auto version = 2;

constexpr auto buffersPerGeneration = 3;
constexpr auto largestSide = 8192;

constexpr std::string_view channelVariable = "EACP_REMOTE_VIEW_CHANNEL";
constexpr std::string_view texturesVariable = "EACP_REMOTE_VIEW_TEXTURES";

// Child to host, first.
struct Hello
{
    static constexpr std::string_view name = "hello";

    int version = 0;

    MIRO_REFLECT(version)
};

// Child to host: the GPU has finished this buffer.
struct FrameReady
{
    static constexpr std::string_view name = "frameReady";

    std::uint64_t generation = 0;
    int index = -1;

    MIRO_REFLECT(generation, index)
};

// Host to child. In points; each one is a new generation, from 1.
struct Resize
{
    static constexpr std::string_view name = "resize";

    std::uint64_t generation = 0;
    float width = 0.f;
    float height = 0.f;
    float scale = 0.f;

    MIRO_REFLECT(generation, width, height, scale)
};

// Host to child: the buffer may be drawn into again.
struct Release
{
    static constexpr std::string_view name = "release";

    std::uint64_t generation = 0;
    int index = -1;

    MIRO_REFLECT(generation, index)
};

// Host to child.
struct Visibility
{
    static constexpr std::string_view name = "visibility";

    bool visible = true;

    MIRO_REFLECT(visible)
};

struct Modifiers
{
    bool shift = false;
    bool control = false;
    bool alt = false;
    bool command = false;

    bool operator==(const Modifiers&) const = default;

    MIRO_REFLECT(shift, control, alt, command)
};

enum class PointerKind
{
    Moved,
    Exited,
    Down,
    Dragged,
    Up,
    Wheel,
    Magnify,

    // The button, if one is held, will never come up.
    Cancelled
};

// Host to child, like the next three. The child answers each with an InputDone
// carrying its sequence.
struct Pointer
{
    static constexpr std::string_view name = "pointer";

    std::uint64_t sequence = 0;
    PointerKind kind = PointerKind::Cancelled;
    float x = 0.f;
    float y = 0.f;
    float deltaX = 0.f;
    float deltaY = 0.f;
    float rawDeltaX = 0.f;
    float rawDeltaY = 0.f;
    eacp::Graphics::MouseButton button = eacp::Graphics::MouseButton::Left;
    Modifiers modifiers;
    int clickCount = 1;
    float pressure = 1.f;
    eacp::Graphics::ScrollPhase scrollPhase = eacp::Graphics::ScrollPhase::None;
    bool preciseWheel = false;
    float magnifyScale = 1.f;
    bool fromTouch = false;
    double timestamp = 0.0;

    MIRO_REFLECT(sequence,
                 kind,
                 x,
                 y,
                 deltaX,
                 deltaY,
                 rawDeltaX,
                 rawDeltaY,
                 button,
                 modifiers,
                 clickCount,
                 pressure,
                 scrollPhase,
                 preciseWheel,
                 magnifyScale,
                 fromTouch,
                 timestamp)
};

struct Key
{
    static constexpr std::string_view name = "key";

    std::uint64_t sequence = 0;
    bool down = true;
    std::string characters;
    std::string charactersIgnoringModifiers;
    int keyCode = -1;
    Modifiers modifiers;
    bool isRepeat = false;
    double timestamp = 0.0;

    MIRO_REFLECT(sequence,
                 down,
                 characters,
                 charactersIgnoringModifiers,
                 keyCode,
                 modifiers,
                 isRepeat,
                 timestamp)
};

// Whether the view has the host's keyboard focus.
struct Focus
{
    static constexpr std::string_view name = "focus";

    std::uint64_t sequence = 0;
    bool focused = false;

    MIRO_REFLECT(sequence, focused)
};

// Tab brought the focus, going forwards or backwards. Follows the Focus.
struct TabInto
{
    static constexpr std::string_view name = "tabInto";

    std::uint64_t sequence = 0;
    bool forwards = true;

    MIRO_REFLECT(sequence, forwards)
};

// Child to host. `kept` false returns a key; it means nothing for other input.
struct InputDone
{
    static constexpr std::string_view name = "inputDone";

    std::uint64_t sequence = 0;
    bool kept = true;

    MIRO_REFLECT(sequence, kept)
};

// Child to host. An image cursor is sent as Default.
struct Cursor
{
    static constexpr std::string_view name = "cursor";

    eacp::Graphics::MouseCursor::Shape shape = eacp::Graphics::MouseCursor::Default;

    MIRO_REFLECT(shape)
};

// Child to host: a component there asked for the keyboard.
struct WantsFocus
{
    static constexpr std::string_view name = "wantsFocus";

    bool wanted = false;

    MIRO_REFLECT(wanted)
};

Pointer toPointer(PointerKind kind, const MouseEvent& event);
eacp::Graphics::MouseEvent toMouseEvent(const Pointer& pointer);

Key toKey(const KeyEvent& event, bool isDown);
KeyEvent toKeyEvent(const Key& key);

// Whether the other side takes a message with these values.
bool isPlausible(const Pointer& pointer);
bool isPlausible(const Key& key);
bool isPlausible(const Cursor& cursor);

struct PixelSize
{
    int width = 0;
    int height = 0;

    bool operator==(const PixelSize&) const = default;
};

PixelSize pixelSizeOf(const Resize& size);
bool isDrawable(const Resize& size);

struct Envelope
{
    std::string type;
    Miro::JSON body;

    MIRO_REFLECT(type, body)
};

// Empty for anything that is not an envelope of a plausible length.
Envelope open(std::string_view text);

std::string seal(Envelope envelope);

template <typename Message>
std::string encode(const Message& message)
{
    return seal({std::string {Message::name}, Miro::toJSON(message)});
}

// Calls `handle` when the envelope holds a Message. Missing fields keep their
// defaults, which no valid message has.
template <typename Message>
bool handleIf(const Envelope& envelope,
              const std::function<void(const Message&)>& handle)
{
    if (envelope.type != Message::name)
        return false;

    handle(Miro::createFromJSON<Message>(envelope.body));
    return true;
}
} // namespace eacp::UI::RemoteViewProtocol
