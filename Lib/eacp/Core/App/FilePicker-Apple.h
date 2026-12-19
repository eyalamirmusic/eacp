#pragma once

#import <Foundation/Foundation.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "FilePicker.h"

namespace eacp::Apps::Detail
{
// An extension with no known type is skipped.
NSArray<UTType*>* contentTypesFor(const Vector<std::string>& extensions);

// public.item when contentTypesFor is empty.
NSArray<UTType*>* documentTypesFor(const Vector<std::string>& extensions);

Vector<std::string> pathsFrom(NSArray<NSURL*>* urls);
} // namespace eacp::Apps::Detail
