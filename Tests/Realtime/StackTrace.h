#pragma once

#include <eacp/Core/Core.h>

namespace RealtimeTests
{
struct StackTrace
{
    static constexpr auto maxFrames = 128;

    static StackTrace capture();

    // Whether only this executable, the C++ runtime and the system allocator ran
    // inside scope, a trace taken earlier by a function that is still active.
    bool isExecutablesOwnSince(const StackTrace& scope) const;

    bool operator==(const StackTrace& other) const;

    void print() const;

    eacp::Array<void*, maxFrames> frames {};
    int frameCount = 0;

private:
    bool contains(void* frame) const;
    int countFramesInside(const StackTrace& scope) const;
};
} // namespace RealtimeTests
