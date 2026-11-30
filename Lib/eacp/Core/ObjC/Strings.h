#pragma once

#import <Foundation/Foundation.h>

#include "CFRef.h"

#include <string>
#include <string_view>

namespace eacp::Strings
{
NSData* toNSData(std::string_view input);

// Never nil: embedded NULs are kept, and invalid UTF-8 becomes U+FFFD.
NSString* toNSString(std::string_view input);
CFRef<CFStringRef> toCFString(std::string_view input);

// Nil-safe, empty for nil; an unpaired surrogate becomes U+FFFD.
std::string toStdString(NSError* error);
std::string toStdString(NSData* data);
std::string toStdString(NSString* string);
std::string toStdString(CFStringRef string);
} // namespace eacp::Strings
