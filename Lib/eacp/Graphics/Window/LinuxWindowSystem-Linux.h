#pragma once

#include "../Primitives/Primitives.h"

#include <eacp/Core/App/Clipboard-Linux.h>

#include <optional>
#include <string>

namespace eacp::Graphics
{
class LinuxSeat;
struct LinuxWindowSurface;

enum class LinuxWindowSystem
{
    None,
    Wayland,
    X11
};

// Decided once per copy; EACP_WINDOW_SYSTEM and EACP_HEADLESS override.
LinuxWindowSystem linuxPreferredWindowSystem();

// Call from a static initialiser, before the preference is decided.
void linuxPreferX11(bool preferred = true);

struct LinuxOutput
{
    Rect frame;
    float scale = 1.f;

    int refreshMilliHz = 0;
};

// Empty with no connection, no output or no mode yet.
std::optional<LinuxOutput> linuxPrimaryOutput();

// The preferred backend's seat; null with no connection.
LinuxSeat* linuxSeat();

// Null and {} until the pointer has entered a window of ours.
LinuxWindowSurface* linuxPointerWindow();
Point linuxPointerPosition();

void linuxRefreshCursor();

void linuxViewFocused(bool wantsTextInput);

// Only the preferred backend's clipboard is installed.
void linuxInstallClipboard(LinuxWindowSystem system, Clipboard::Backend backend);
void linuxClearClipboard(LinuxWindowSystem system);

// One file:// URI per path, CRLF separated.
std::string linuxUriList(const Vector<std::string>& paths);

// Local paths only; comments and other hosts or schemes are skipped.
Vector<std::string> linuxPathsFromUriList(std::string_view list);
} // namespace eacp::Graphics
