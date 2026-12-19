#pragma once

#import <Metal/Metal.h>

namespace eacp::GPU::Detail
{
// A failure with no diagnostic, which the same build may not repeat.
bool isTransientBuildFailure(NSError* error);

void logBuildFailure(const char* what, NSError* error, int attempt, bool retrying);

void waitBeforeBuildRetry(int attempt);

constexpr auto buildAttempts = 3;

// `build` returns a +1 object. Retries it up to buildAttempts times while it
// fails transiently, and logs every failure.
template <typename Result, typename Build>
Result buildRetryingTransientFailures(const char* what, const Build& build)
{
    for (auto attempt = 1;; ++attempt)
    {
        NSError* error = nil;
        Result result = build(&error);

        if (result != nil)
            return result;

        const auto retrying =
            attempt < buildAttempts && isTransientBuildFailure(error);

        logBuildFailure(what, error, attempt, retrying);

        if (!retrying)
            return nil;

        waitBeforeBuildRetry(attempt);
    }
}

// Logs the buffer's GPU failure when it completes. Call before committing it.
void reportFailureOf(id<MTLCommandBuffer> buffer);
} // namespace eacp::GPU::Detail
