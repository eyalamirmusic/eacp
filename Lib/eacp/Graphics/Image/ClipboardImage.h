#pragma once

#include "Image.h"

#include <eacp/Core/App/Clipboard.h>

// The image half of Core's Clipboard, here because Image is Graphics'. Same
// rules as the text: every call reads or writes the system clipboard, nothing
// is cached, and a platform with no image clipboard answers false and empty.
//
// macOS and iOS read and write PNG on the pasteboard, and read TIFF, JPEG and
// whatever else ImageIO decodes. Windows writes PNG and CF_DIBV5 and reads
// either, or any CF_DIB another application leaves. Linux, Android and the web
// have no image clipboard here yet: hasImage is false and getImage is empty.

namespace eacp::Clipboard
{
// Replaces whatever the clipboard held with the image. False for an empty
// image, and where there is no image clipboard.
bool copyImage(const Graphics::Image& image);

// The clipboard's image, decoded to RGBA, or an invalid Image when it holds
// none. On iOS, reading shows the system's paste banner, as a text read does.
Graphics::Image getImage();

// Whether getImage would return one, asked from the clipboard's types alone,
// so it neither decodes nor shows a paste banner.
bool hasImage();
} // namespace eacp::Clipboard
