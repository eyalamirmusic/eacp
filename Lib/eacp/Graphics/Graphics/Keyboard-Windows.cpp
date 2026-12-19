#include <eacp/Core/Utils/WinInclude.h>

#include "KeyboardNative.h"
#include <eacp/Core/Utils/Strings.h>

namespace eacp::Graphics
{

namespace
{
struct KeyMapping
{
    uint16_t keyCode;
    int vk;
};

constexpr KeyMapping keyMappings[] = {
    {KeyCode::A, 'A'},
    {KeyCode::S, 'S'},
    {KeyCode::D, 'D'},
    {KeyCode::F, 'F'},
    {KeyCode::H, 'H'},
    {KeyCode::G, 'G'},
    {KeyCode::Z, 'Z'},
    {KeyCode::X, 'X'},
    {KeyCode::C, 'C'},
    {KeyCode::V, 'V'},
    {KeyCode::B, 'B'},
    {KeyCode::Q, 'Q'},
    {KeyCode::W, 'W'},
    {KeyCode::E, 'E'},
    {KeyCode::R, 'R'},
    {KeyCode::Y, 'Y'},
    {KeyCode::T, 'T'},
    {KeyCode::O, 'O'},
    {KeyCode::U, 'U'},
    {KeyCode::I, 'I'},
    {KeyCode::P, 'P'},
    {KeyCode::L, 'L'},
    {KeyCode::J, 'J'},
    {KeyCode::K, 'K'},
    {KeyCode::N, 'N'},
    {KeyCode::M, 'M'},

    {KeyCode::Num0, '0'},
    {KeyCode::Num1, '1'},
    {KeyCode::Num2, '2'},
    {KeyCode::Num3, '3'},
    {KeyCode::Num4, '4'},
    {KeyCode::Num5, '5'},
    {KeyCode::Num6, '6'},
    {KeyCode::Num7, '7'},
    {KeyCode::Num8, '8'},
    {KeyCode::Num9, '9'},

    {KeyCode::Space, VK_SPACE},
    {KeyCode::Return, VK_RETURN},
    {KeyCode::Tab, VK_TAB},
    {KeyCode::Delete, VK_BACK},
    {KeyCode::Escape, VK_ESCAPE},
    {KeyCode::Back, VK_BROWSER_BACK},

    {KeyCode::LeftArrow, VK_LEFT},
    {KeyCode::RightArrow, VK_RIGHT},
    {KeyCode::DownArrow, VK_DOWN},
    {KeyCode::UpArrow, VK_UP},

    {KeyCode::F1, VK_F1},
    {KeyCode::F2, VK_F2},
    {KeyCode::F3, VK_F3},
    {KeyCode::F4, VK_F4},
    {KeyCode::F5, VK_F5},
    {KeyCode::F6, VK_F6},
    {KeyCode::F7, VK_F7},
    {KeyCode::F8, VK_F8},
    {KeyCode::F9, VK_F9},
    {KeyCode::F10, VK_F10},
    {KeyCode::F11, VK_F11},
    {KeyCode::F12, VK_F12},

    {KeyCode::Minus, VK_OEM_MINUS},
    {KeyCode::Equals, VK_OEM_PLUS},
    {KeyCode::LeftBracket, VK_OEM_4},
    {KeyCode::RightBracket, VK_OEM_6},
    {KeyCode::Backslash, VK_OEM_5},
    {KeyCode::Semicolon, VK_OEM_1},
    {KeyCode::Quote, VK_OEM_7},
    {KeyCode::Comma, VK_OEM_COMMA},
    {KeyCode::Period, VK_OEM_PERIOD},
    {KeyCode::Slash, VK_OEM_2},
    {KeyCode::Grave, VK_OEM_3},

    {KeyCode::Home, VK_HOME},
    {KeyCode::End, VK_END},
    {KeyCode::PageUp, VK_PRIOR},
    {KeyCode::PageDown, VK_NEXT},
    {KeyCode::ForwardDelete, VK_DELETE},
    {KeyCode::CapsLock, VK_CAPITAL},

    {KeyCode::Shift, VK_LSHIFT},
    {KeyCode::RightShift, VK_RSHIFT},
    {KeyCode::Control, VK_LCONTROL},
    {KeyCode::RightControl, VK_RCONTROL},
    {KeyCode::Option, VK_LMENU},
    {KeyCode::RightOption, VK_RMENU},
    {KeyCode::Command, VK_LWIN},
    {KeyCode::RightCommand, VK_RWIN},

    {KeyCode::KeypadEnter, VK_RETURN},
    {KeyCode::Keypad0, VK_NUMPAD0},
    {KeyCode::Keypad1, VK_NUMPAD1},
    {KeyCode::Keypad2, VK_NUMPAD2},
    {KeyCode::Keypad3, VK_NUMPAD3},
    {KeyCode::Keypad4, VK_NUMPAD4},
    {KeyCode::Keypad5, VK_NUMPAD5},
    {KeyCode::Keypad6, VK_NUMPAD6},
    {KeyCode::Keypad7, VK_NUMPAD7},
    {KeyCode::Keypad8, VK_NUMPAD8},
    {KeyCode::Keypad9, VK_NUMPAD9},
    {KeyCode::KeypadDecimal, VK_DECIMAL},
    {KeyCode::KeypadPlus, VK_ADD},
    {KeyCode::KeypadMinus, VK_SUBTRACT},
    {KeyCode::KeypadMultiply, VK_MULTIPLY},
    {KeyCode::KeypadDivide, VK_DIVIDE},
    {KeyCode::KeypadClear, VK_CLEAR},
};

int toVirtualKey(uint16_t keyCode)
{
    for (auto& mapping: keyMappings)
        if (mapping.keyCode == keyCode)
            return mapping.vk;

    return 0;
}

std::string characterForVirtualKey(int vk)
{
    unsigned char keyState[256] = {0};
    GetKeyboardState(keyState);

    wchar_t buffer[4] = {0};
    int result = ToUnicode(vk, 0, keyState, buffer, 4, 0);

    if (result > 0)
        return Strings::narrow(std::wstring(buffer, result));

    return "";
}
} // namespace

uint16_t keyCodeFromVirtualKey(int vk)
{
    for (auto& mapping: keyMappings)
        if (mapping.vk == vk)
            return mapping.keyCode;

    return KeyCode::Unknown;
}

// Resolves the generic modifier codes to a side.
uint16_t keyCodeFromKeyMessage(int vk, LPARAM lParam)
{
    const auto extended = (lParam & 0x01000000) != 0;

    switch (vk)
    {
        case VK_SHIFT:
        {
            const auto scanCode = (UINT) ((lParam >> 16) & 0xFF);
            const auto sided = (int) MapVirtualKeyW(scanCode, MAPVK_VSC_TO_VK_EX);
            return keyCodeFromVirtualKey(sided == VK_RSHIFT ? VK_RSHIFT : VK_LSHIFT);
        }
        case VK_CONTROL:
            return keyCodeFromVirtualKey(extended ? VK_RCONTROL : VK_LCONTROL);
        case VK_MENU:
            return keyCodeFromVirtualKey(extended ? VK_RMENU : VK_LMENU);
        default:
            return keyCodeFromVirtualKey(vk);
    }
}

// What the key types with Control, Alt and AltGr released and Shift kept.
std::string charactersIgnoringModifiersForVirtualKey(int vk)
{
    BYTE keyState[256] = {};

    if (!GetKeyboardState(keyState))
        return {};

    for (auto modifier: {VK_CONTROL, VK_LCONTROL, VK_RCONTROL})
        keyState[modifier] = 0;

    for (auto modifier: {VK_MENU, VK_LMENU, VK_RMENU})
        keyState[modifier] = 0;

    constexpr auto leaveKeyboardStateAlone = UINT {0x4};
    constexpr auto bufferLength = 8;

    const auto key = static_cast<UINT>(vk);
    wchar_t buffer[bufferLength] = {};
    auto length = ToUnicodeEx(key,
                              MapVirtualKeyW(key, MAPVK_VK_TO_VSC),
                              keyState,
                              buffer,
                              bufferLength,
                              leaveKeyboardStateAlone,
                              GetKeyboardLayout(0));

    if (length <= 0)
        return {};

    return Strings::narrow(std::wstring(buffer, static_cast<size_t>(length)));
}

int virtualKeyFromKeyCode(uint16_t keyCode)
{
    return toVirtualKey(keyCode);
}

std::optional<uint16_t> Detail::windowKeyCodeFor(uint16_t keyCode)
{
    auto vk = toVirtualKey(keyCode);

    if (vk == 0)
        return {};

    return static_cast<uint16_t>(vk);
}

namespace
{
bool isVirtualKeyDown(int vk)
{
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}
} // namespace

bool Keyboard::isKeyPressed(uint16_t keyCode)
{
    auto vk = Detail::windowKeyCodeFor(keyCode);
    return vk && isVirtualKeyDown(*vk);
}

// `command` is the Windows key.
ModifierKeys Keyboard::getModifiers()
{
    return {.shift = isVirtualKeyDown(VK_SHIFT),
            .control = isVirtualKeyDown(VK_CONTROL),
            .alt = isVirtualKeyDown(VK_MENU),
            .command = isVirtualKeyDown(VK_LWIN) || isVirtualKeyDown(VK_RWIN)};
}

Vector<Key> Keyboard::getPressedKeys()
{
    Vector<Key> keys;

    for (auto& mapping: keyMappings)
    {
        if (isVirtualKeyDown(mapping.vk))
        {
            Key key;
            key.keyCode = mapping.keyCode;
            key.character = characterForVirtualKey(mapping.vk);
            keys.add(key);
        }
    }

    return keys;
}

std::string Keyboard::keyCodeToCharacter(uint16_t keyCode)
{
    int vk = toVirtualKey(keyCode);
    if (vk == 0)
        return "";

    return characterForVirtualKey(vk);
}

} // namespace eacp::Graphics
