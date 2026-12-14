#pragma once

// What the macOS panels and the iOS document picker share: extensions as the
// content types they filter by, and their URLs as paths. Objective-C++ only.

#import <Foundation/Foundation.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "App.h"

namespace eacp::Apps::Detail
{
// Extensions ("wav", "gestures") as content types, in order, a repeat dropped.
// An extension the system knows no type for is skipped rather than dropping the
// whole filter.
NSArray<UTType*>* contentTypesFor(const Vector<std::string>& extensions);

// contentTypesFor, or public.item -- any file -- when that is empty: the
// document picker must be given something to open.
NSArray<UTType*>* documentTypesFor(const Vector<std::string>& extensions);

// Each file URL's path, in order; a URL with no path is skipped.
Vector<std::string> pathsFrom(NSArray<NSURL*>* urls);
} // namespace eacp::Apps::Detail
