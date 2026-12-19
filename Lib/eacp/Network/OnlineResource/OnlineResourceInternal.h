#pragma once

#include "OnlineResource.h"

#include "../HTTP/Http.h"

#include <functional>
#include <optional>

namespace eacp
{
// A result from prepare ends the fetch before any request. deliver runs once,
// on the main thread.
void runOnlineResourceFetch(
    std::function<std::optional<OnlineResource::Result>()> prepare,
    HTTP::Request request,
    std::string partPath,
    std::function<OnlineResource::Result(const HTTP::Response&)> complete,
    std::function<void(OnlineResource::Result)> deliver);

bool onlineResourceFetchCanBlock();
} // namespace eacp
