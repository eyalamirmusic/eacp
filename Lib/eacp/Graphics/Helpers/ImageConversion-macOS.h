#pragma once

#import <Cocoa/Cocoa.h>

namespace eacp::Graphics
{
class Image;

// Autoreleased; nil on an empty image.
NSImage* toNSImage(const Image& image);
} // namespace eacp::Graphics
