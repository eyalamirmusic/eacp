#pragma once

#include "Image.h"

#include <eacp/Core/App/Clipboard.h>

// Linux, Android and the web have no image clipboard: false and empty.
namespace eacp::Clipboard
{
// False for an empty image.
bool copyImage(const Graphics::Image& image);

// Invalid when the clipboard holds none. On iOS, shows the paste banner.
Graphics::Image getImage();

// Never decodes or shows a paste banner.
bool hasImage();
} // namespace eacp::Clipboard
