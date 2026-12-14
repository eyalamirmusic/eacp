#pragma once

#import <Foundation/Foundation.h>

#include "Share.h"

#include <memory>

namespace eacp::Share::Detail
{
// What both Apple share sheets take: a file URL per file, then the text as a
// string and the URL as a URL. Autoreleased.
NSArray* shareItemsFor(const ShareOptions& options);

// A callback that only its first call reaches, for a platform that may report
// an ending more than once (a sheet whose service then reports again).
template <typename Result>
std::function<void(Result)> firstCallOnly(std::function<void(Result)> callback)
{
    auto called = std::make_shared<bool>(false);

    return [called, callback = std::move(callback)](Result result)
    {
        if (*called)
            return;

        *called = true;
        callback(result);
    };
}
} // namespace eacp::Share::Detail
