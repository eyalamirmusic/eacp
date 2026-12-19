#include "ClipboardImage.h"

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
