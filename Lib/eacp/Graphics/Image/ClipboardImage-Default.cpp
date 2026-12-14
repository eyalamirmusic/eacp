#include "ClipboardImage.h"

// Linux, Android and the web: no image clipboard yet, so the answers a machine
// with no clipboard gives.

namespace eacp::Clipboard
{
bool copyImage(const Graphics::Image&)
{
    return false;
}

Graphics::Image getImage()
{
    return {};
}

bool hasImage()
{
    return false;
}
} // namespace eacp::Clipboard
