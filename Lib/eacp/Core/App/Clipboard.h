#pragma once

#include "../Utils/Common.h"

namespace eacp::Clipboard
{
bool copyText(std::string_view text);
bool copyFiles(const Vector<std::string>& paths);

// The clipboard's text, or empty when it holds none — an image, a file promise,
// or nothing at all. Empty is also what a platform without a clipboard returns,
// so a caller never has to special-case that.
//
// Reads the system clipboard on every call rather than caching. Another
// application may have written to it since, and a stale paste is a worse
// failure than a slow one.
//
// Named to match the same function on jamierpond/eacp, which arrived first and
// already has callers; keeping two spellings of one idea in a young API is not
// worth the consistency with copyText.
std::string getText();

// Whether getText would return anything. Lets a Paste menu item be enabled
// without pulling the payload across, which for a large clipboard is not free.
bool hasText();

// The local files on the clipboard, as absolute paths in the order they were
// copied: what a Copy in Finder, Explorer or a Linux file manager puts there,
// and what copyFiles writes. A link to anything but a local file is left out.
// Empty when there are none, and always on Android and the web, whose
// clipboards hold content URIs or nothing a path can name.
//
// Images are in Graphics (Graphics/Image/ClipboardImage.h), which owns Image.
Vector<std::string> getFiles();

// Whether getFiles would return anything, asked without reading the list.
bool hasFiles();
} // namespace eacp::Clipboard
