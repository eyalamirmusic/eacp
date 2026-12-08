#pragma once

namespace eacp::Gallery
{
// On Windows the gallery is a GUI-subsystem app, which a terminal starts with no
// stdout or stderr: those it lacks are pointed at the terminal's console, so
// `Gallery --list` and a console demo print there. A stream already redirected
// (a pipe, a file, the launcher's capture) is left alone. Nothing elsewhere.
void useParentConsole();
} // namespace eacp::Gallery
