#include "KeyboardNative.h"

#include "../Window/Window.h"

namespace eacp::Graphics
{

bool Keyboard::isKeyPressed(const Window& window, uint16_t keyCode)
{
    auto nativeCode = Detail::windowKeyCodeFor(keyCode);
    return nativeCode && window.isKeyPressed(*nativeCode);
}

bool Keyboard::isShiftPressed(const Window& window)
{
    return getModifiers(window).shift;
}

bool Keyboard::isControlPressed(const Window& window)
{
    return getModifiers(window).control;
}

bool Keyboard::isAltPressed(const Window& window)
{
    return getModifiers(window).alt;
}

bool Keyboard::isCommandPressed(const Window& window)
{
    return getModifiers(window).command;
}

ModifierKeys Keyboard::getModifiers(const Window& window)
{
    return window.getModifiers();
}

bool Keyboard::isShiftPressed()
{
    return getModifiers().shift;
}

bool Keyboard::isControlPressed()
{
    return getModifiers().control;
}

bool Keyboard::isAltPressed()
{
    return getModifiers().alt;
}

bool Keyboard::isCommandPressed()
{
    return getModifiers().command;
}

} // namespace eacp::Graphics
