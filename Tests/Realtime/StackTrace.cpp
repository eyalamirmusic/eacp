#include "StackTrace.h"

#include <dlfcn.h>
#include <execinfo.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <string_view>

namespace RealtimeTests
{
namespace
{
void* findExecutableBase()
{
    static const auto addressInExecutable = 0;

    auto info = Dl_info {};
    dladdr(&addressInExecutable, &info);
    return info.dli_fbase;
}

bool isCppRuntimeOrAllocator(std::string_view imagePath)
{
    constexpr auto prefixes = std::array<std::string_view, 4> {
        "libc++", "libstdc++", "libgcc_s", "libsystem_malloc"};

    auto name = imagePath.substr(imagePath.rfind('/') + 1);

    return std::any_of(prefixes.begin(),
                       prefixes.end(),
                       [&](auto prefix) { return name.starts_with(prefix); });
}

bool isInAnotherImage(void* frame)
{
    static const auto executableBase = findExecutableBase();

    auto info = Dl_info {};

    if (dladdr(frame, &info) == 0 || info.dli_fbase == executableBase)
        return false;

    return !isCppRuntimeOrAllocator(info.dli_fname);
}
} // namespace

StackTrace StackTrace::capture()
{
    auto trace = StackTrace {};
    trace.frameCount = backtrace(trace.frames.data(), maxFrames);
    return trace;
}

bool StackTrace::contains(void* frame) const
{
    auto* end = frames.data() + frameCount;
    return std::find(frames.data(), end, frame) != end;
}

int StackTrace::countFramesInside(const StackTrace& scope) const
{
    // A full buffer has lost its outermost frames, so depths do not compare.
    auto count = frameCount;

    while (count > 0 && scope.contains(frames[count - 1]))
        --count;

    return count;
}

bool StackTrace::isExecutablesOwnSince(const StackTrace& scope) const
{
    auto* begin = frames.data();
    return std::none_of(begin, begin + countFramesInside(scope), isInAnotherImage);
}

bool StackTrace::operator==(const StackTrace& other) const
{
    return std::equal(frames.data(),
                      frames.data() + frameCount,
                      other.frames.data(),
                      other.frames.data() + other.frameCount);
}

void StackTrace::print() const
{
    auto* symbols = backtrace_symbols(frames.data(), frameCount);

    for (auto frame = 0; symbols != nullptr && frame < frameCount; ++frame)
        eacp::Console::printError(symbols[frame]);

    std::free(symbols);
}
} // namespace RealtimeTests
