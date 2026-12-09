#pragma once

namespace eacp::Gallery
{
// On Linux, whether this gallery process keeps the X11 preference a module it
// links asks for (the GTK WebView's) or withdraws it, taking Wayland where a
// compositor answers as a process linking no such module does. Called before
// anything opens a window. Nothing elsewhere.
void keepX11Preference(bool keep);
} // namespace eacp::Gallery
