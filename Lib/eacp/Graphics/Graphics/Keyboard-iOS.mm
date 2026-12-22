#include "Keyboard-iOS.h"
#include "KeyboardNative.h"
#include "../Input/HidKeyCodes.h"

#import <UIKit/UIKit.h>

#include <eacp/Core/ObjC/Strings.h>


namespace eacp::Graphics
{
namespace
{
struct IosKeyboardState
{
    Vector<Key> pressed;
    ModifierKeys modifiers;
};

IosKeyboardState& iosKeyboardState()
{
    static auto state = IosKeyboardState {};
    return state;
}

ModifierKeys iosModifiersFromFlags(UIKeyModifierFlags modifierFlags)
{
    auto modifiers = ModifierKeys {};
    modifiers.shift = (modifierFlags & UIKeyModifierShift) != 0;
    modifiers.control = (modifierFlags & UIKeyModifierControl) != 0;
    modifiers.alt = (modifierFlags & UIKeyModifierAlternate) != 0;
    modifiers.command = (modifierFlags & UIKeyModifierCommand) != 0;
    return modifiers;
}
} // namespace

KeyEvent iosKeyEventFromPress(UIPress* press, KeyEventType type)
{
    auto* key = press.key;
    auto event = KeyEvent {};
    event.characters = Strings::toStdString(key.characters);
    event.charactersIgnoringModifiers = Strings::toStdString(key.charactersIgnoringModifiers);
    event.keyCode = keyCodeFromHidUsage((uint32_t) key.keyCode);
    event.type = type;
    event.modifiers = iosModifiersFromFlags(key.modifierFlags);
    event.timestamp = press.timestamp;
    return event;
}

void iosKeyboardEvent(const KeyEvent& event)
{
    auto& state = iosKeyboardState();
    state.modifiers = event.modifiers;

    if (event.keyCode == KeyCode::Unknown)
        return;

    auto isThisKey = [&event](const Key& key)
    { return key.keyCode == event.keyCode; };

    state.pressed.removeIndexesMatching(isThisKey);

    if (event.type == KeyEventType::Down)
        state.pressed.add(Key {event.keyCode, event.charactersIgnoringModifiers});
}

bool Keyboard::isKeyPressed(uint16_t keyCode)
{
    auto isThisKey = [keyCode](const Key& key) { return key.keyCode == keyCode; };

    return iosKeyboardState().pressed.findIf(isThisKey) != nullptr;
}

ModifierKeys Keyboard::getModifiers()
{
    return iosKeyboardState().modifiers;
}

std::optional<uint16_t> Detail::windowKeyCodeFor(uint16_t keyCode)
{
    return keyCode;
}

// Always empty: UIKit maps a key to text only during a press.
std::string Keyboard::keyCodeToCharacter(uint16_t)
{
    return "";
}

Vector<Key> Keyboard::getPressedKeys()
{
    return iosKeyboardState().pressed;
}

} // namespace eacp::Graphics
