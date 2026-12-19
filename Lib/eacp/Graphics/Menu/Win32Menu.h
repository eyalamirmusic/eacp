#pragma once

#include <eacp/Core/Utils/WinInclude.h>

namespace eacp::Graphics::detail
{
// On WM_COMMAND. False when the id is not this window's menu bar's: fall
// through to DefWindowProcW.
bool handleWin32MenuCommand(HWND hwnd, unsigned id);

// On WM_INITMENUPOPUP.
void updateWin32MenuEnabledState(HWND hwnd);

// From the window's teardown.
void removeWin32MenuBar(HWND hwnd);
} // namespace eacp::Graphics::detail
