#pragma once

#import <Foundation/Foundation.h>

#include "Share.h"

#include <memory>

namespace eacp::Share::Detail
{
// Autoreleased.
NSArray* shareItemsFor(const ShareOptions& options);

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
