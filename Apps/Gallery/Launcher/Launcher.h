#pragma once

#include "../Demo.h"

namespace eacp::Gallery
{
// The gallery's LauncherMain. With no argument it opens the launcher window; on
// the web that takes the canvas, and launching a demo opens its page in the
// same tab. On the desktop, `--self-test [--live] [--snapshot <dir>] [--run <demo> [args...]]`
// checks the launcher headlessly: the list grouped by module, and a child's
// output and exit code captured into a console view, through the gallery's own
// executable (`--self-test-child`, a mode of its own for that). `--live` also
// opens the launcher window and launches a console and a windowed demo from it,
// `--snapshot` renders the launcher and a console window into PNGs there, and
// `--run` runs a real console demo through the same capture and prints what it
// caught.
int runLauncher(Span<const Demo> demos, int argc, char** argv);
} // namespace eacp::Gallery
