#pragma once

#include <eacp/Core/Utils/WinInclude.h>

namespace eacp::Graphics
{
// Idempotent.
void ensureDarkModeAppInitialised();

// When isThemeChangeMessage() is true.
void refreshMenuTheme();

void applyTitleBarTheme(HWND hwnd, bool dark);

// For WM_SETTINGCHANGE's lParam.
bool isThemeChangeMessage(LPARAM lParam);
} // namespace eacp::Graphics
