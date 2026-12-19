#pragma once

#include "../Utils/Common.h"

namespace eacp::Clipboard
{
bool copyText(std::string_view text);
bool copyFiles(const Vector<std::string>& paths);

// Empty when the clipboard holds no text, or where there is no clipboard.
std::string getText();
bool hasText();

// Absolute paths of the local files on the clipboard, in copy order. Always
// empty on Android and the web. Images: Graphics/Image/ClipboardImage.h.
Vector<std::string> getFiles();
bool hasFiles();
} // namespace eacp::Clipboard
