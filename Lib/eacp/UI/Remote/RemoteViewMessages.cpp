#include "RemoteViewMessages.h"

#include <cmath>

namespace eacp::UI::RemoteViewProtocol
{
namespace
{
constexpr auto longestMessage = std::size_t {4096};

int devicePixels(float points, float scale)
{
    constexpr auto roundingSlack = 0.001f;
    const auto pixels = std::ceil(points * scale - roundingSlack);

    return pixels >= 1.f && pixels <= (float) largestSide ? (int) pixels : 0;
}

// Escaped as JSON, both of a key's strings still fit in a message.
constexpr auto mostKeyCharacters = std::size_t {128};

template <typename Enum>
bool isWithinEnum(Enum value, Enum last)
{
    return (int) value >= 0 && (int) value <= (int) last;
}

Modifiers toModifiers(const ModifierKeys& keys)
{
    return {keys.shift, keys.control, keys.alt, keys.command};
}

ModifierKeys toModifierKeys(const Modifiers& modifiers)
{
    return {modifiers.shift, modifiers.control, modifiers.alt, modifiers.command};
}

eacp::Graphics::MouseEventType typeOf(PointerKind kind)
{
    using Type = eacp::Graphics::MouseEventType;

    switch (kind)
    {
        case PointerKind::Moved:
            return Type::Moved;
        case PointerKind::Exited:
        case PointerKind::Cancelled:
            return Type::Exited;
        case PointerKind::Down:
            return Type::Down;
        case PointerKind::Dragged:
            return Type::Dragged;
        case PointerKind::Up:
            return Type::Up;
        case PointerKind::Wheel:
            return Type::Wheel;
        case PointerKind::Magnify:
            return Type::Magnify;
    }

    return Type::Moved;
}
} // namespace

PixelSize pixelSizeOf(const Resize& size)
{
    return {devicePixels(size.width, size.scale),
            devicePixels(size.height, size.scale)};
}

bool isDrawable(const Resize& size)
{
    const auto pixels = pixelSizeOf(size);

    return size.generation > 0 && size.scale > 0.f && pixels.width > 0
           && pixels.height > 0;
}

Pointer toPointer(PointerKind kind, const MouseEvent& event)
{
    return {.kind = kind,
            .x = event.position.x,
            .y = event.position.y,
            .deltaX = event.delta.x,
            .deltaY = event.delta.y,
            .rawDeltaX = event.rawDelta.x,
            .rawDeltaY = event.rawDelta.y,
            .button = event.button,
            .modifiers = toModifiers(event.modifiers),
            .clickCount = event.clickCount,
            .pressure = event.pressure,
            .scrollPhase = event.scrollPhase,
            .preciseWheel = event.preciseWheel,
            .magnifyScale = event.magnifyScale,
            .fromTouch = event.fromTouch,
            .timestamp = event.timestamp};
}

eacp::Graphics::MouseEvent toMouseEvent(const Pointer& pointer)
{
    return {.pos = {pointer.x, pointer.y},
            .downPos = {pointer.x, pointer.y},
            .delta = {pointer.deltaX, pointer.deltaY},
            .rawDelta = {pointer.rawDeltaX, pointer.rawDeltaY},
            .type = typeOf(pointer.kind),
            .button = pointer.button,
            .modifiers = toModifierKeys(pointer.modifiers),
            .clickCount = pointer.clickCount,
            .pressure = pointer.pressure,
            .timestamp = pointer.timestamp,
            .preciseScrolling = pointer.preciseWheel,
            .scrollPhase = pointer.scrollPhase,
            .magnifyScale = pointer.magnifyScale,
            .fromTouch = pointer.fromTouch};
}

Key toKey(const KeyEvent& event, bool isDown)
{
    return {.down = isDown,
            .characters = event.characters,
            .charactersIgnoringModifiers = event.charactersIgnoringModifiers,
            .keyCode = event.keyCode,
            .modifiers = toModifiers(event.modifiers),
            .isRepeat = event.isRepeat,
            .timestamp = event.timestamp};
}

KeyEvent toKeyEvent(const Key& key)
{
    using Type = eacp::Graphics::KeyEventType;

    return {.characters = key.characters,
            .charactersIgnoringModifiers = key.charactersIgnoringModifiers,
            .keyCode = (std::uint16_t) key.keyCode,
            .type = key.down ? Type::Down : Type::Up,
            .modifiers = toModifierKeys(key.modifiers),
            .isRepeat = key.isRepeat,
            .timestamp = key.timestamp};
}

bool isPlausible(const Pointer& pointer)
{
    constexpr auto farthest = 1.0e7f;

    for (const auto length: {pointer.x,
                             pointer.y,
                             pointer.deltaX,
                             pointer.deltaY,
                             pointer.rawDeltaX,
                             pointer.rawDeltaY})
        if (!(std::abs(length) <= farthest))
            return false;

    return isWithinEnum(pointer.kind, PointerKind::Cancelled)
           && isWithinEnum(pointer.button, eacp::Graphics::MouseButton::Other)
           && isWithinEnum(pointer.scrollPhase,
                           eacp::Graphics::ScrollPhase::MomentumEnded)
           && pointer.clickCount >= 0 && std::isfinite(pointer.pressure)
           && std::isfinite(pointer.magnifyScale) && pointer.magnifyScale > 0.f
           && std::isfinite(pointer.timestamp);
}

bool isPlausible(const Key& key)
{
    return key.keyCode >= 0 && key.keyCode <= 0xFFFF
           && key.characters.size() <= mostKeyCharacters
           && key.charactersIgnoringModifiers.size() <= mostKeyCharacters
           && std::isfinite(key.timestamp);
}

bool isPlausible(const Cursor& cursor)
{
    return isWithinEnum(cursor.shape, eacp::Graphics::MouseCursor::Crosshair);
}

Envelope open(std::string_view text)
{
    if (text.size() > longestMessage)
        return {};

    return Miro::createFromJSONString<Envelope>(text);
}

std::string seal(Envelope envelope)
{
    return Miro::toJSONString(envelope);
}
} // namespace eacp::UI::RemoteViewProtocol
