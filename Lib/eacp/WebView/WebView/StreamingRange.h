#pragma once

#include "../Common.h"

#include "WebView.h"

namespace eacp::Graphics
{
enum class RangeRequest
{
    Full,
    Partial,
    Unsatisfiable,
};

struct ResolvedRange
{
    RangeRequest kind = RangeRequest::Full;
    ByteRange served {};
};

// A missing, malformed or multi-range header resolves to Full.
ResolvedRange resolveRangeHeader(std::string_view headerValue, RangeSize size);

// Only valid for a non-empty served range.
std::string contentRangeValue(const ByteRange& served, RangeSize size);

struct StreamingResponsePlan
{
    int statusCode = 200;
    Vector<std::pair<std::string, std::string>> headers;
    ByteRange served {};
    bool hasBody = false;
};

StreamingResponsePlan planStreamingResponse(std::string_view rangeHeader,
                                            const StreamingResource& resource);
} // namespace eacp::Graphics
