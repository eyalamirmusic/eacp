#import <Carbon/Carbon.h>
#import <Cocoa/Cocoa.h>

#include "Keyboard-MacOS.h"

#include <eacp/Core/ObjC/Strings.h>
#include <eacp/Core/Utils/Strings.h>

#include "KeyboardNative.h"

namespace eacp::Graphics
{

namespace
{
ModifierKeys modifierKeysFromFlags(NSEventModifierFlags flags)
{
    return {.shift = (flags & NSEventModifierFlagShift) != 0,
            .control = (flags & NSEventModifierFlagControl) != 0,
            .alt = (flags & NSEventModifierFlagOption) != 0,
            .command = (flags & NSEventModifierFlagCommand) != 0};
}
} // namespace

ModifierKeys modifierKeysFromEvent(NSEvent* event)
{
    return modifierKeysFromFlags(event.modifierFlags);
}

KeyEvent keyEventFrom(NSEvent* event, KeyEventType type)
{
    auto e = KeyEvent();

    e.characters = Strings::toStdString(event.characters);
    e.charactersIgnoringModifiers =
        Strings::toStdString(event.charactersIgnoringModifiers);

    e.keyCode = event.keyCode;
    e.type = type;
    e.modifiers = modifierKeysFromEvent(event);
    e.isRepeat = event.isARepeat;
    e.timestamp = event.timestamp;

    return e;
}

bool Keyboard::isKeyPressed(uint16_t keyCode)
{
    return CGEventSourceKeyState(kCGEventSourceStateCombinedSessionState, keyCode);
}

ModifierKeys Keyboard::getModifiers()
{
    return modifierKeysFromFlags(NSEvent.modifierFlags);
}

// KeyCodes are the Mac's own virtual key codes, all of which are below 0x80;
// the ones above (Back, Unknown) name no Mac key.
std::optional<uint16_t> Detail::windowKeyCodeFor(uint16_t keyCode)
{
    if (keyCode >= 0x80)
        return {};

    return keyCode;
}

std::string Keyboard::keyCodeToCharacter(uint16_t keyCode)
{
    auto inputSource = TISCopyCurrentKeyboardInputSource();

    if (inputSource == nullptr)
        return "";

    auto layoutData = static_cast<CFDataRef>(
        TISGetInputSourceProperty(inputSource, kTISPropertyUnicodeKeyLayoutData));

    if (layoutData == nullptr)
    {
        CFRelease(inputSource);
        return "";
    }

    auto keyboardLayout =
        reinterpret_cast<const UCKeyboardLayout*>(CFDataGetBytePtr(layoutData));

    UInt32 deadKeyState = 0;
    UniChar chars[4];
    UniCharCount actualLength = 0;

    OSStatus status = UCKeyTranslate(keyboardLayout,
                                     keyCode,
                                     kUCKeyActionDown,
                                     0,
                                     LMGetKbdType(),
                                     kUCKeyTranslateNoDeadKeysBit,
                                     &deadKeyState,
                                     4,
                                     &actualLength,
                                     chars);

    CFRelease(inputSource);

    if (status != noErr || actualLength == 0)
        return "";

    return Strings::toUtf8(
        {reinterpret_cast<const char16_t*>(chars), (std::size_t) actualLength});
}

Vector<Key> Keyboard::getPressedKeys()
{
    auto pressed = Vector<Key>();

    for (uint16_t keyCode = 0; keyCode <= 0x7F; ++keyCode)
    {
        if (CGEventSourceKeyState(kCGEventSourceStateCombinedSessionState, keyCode))
            pressed.add({keyCode, keyCodeToCharacter(keyCode)});
    }

    return pressed;
}

} // namespace eacp::Graphics
