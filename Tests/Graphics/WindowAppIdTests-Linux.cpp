#include "Common.h"

#include <eacp/Core/Platform/Platform.h>
#include <eacp/Graphics/Window/LinuxWindowNative-Linux.h>

using namespace nano;
using namespace eacp::Graphics;

namespace WindowAppIdTests
{
namespace
{
std::string resolvedAppId(const WindowOptions& options)
{
    auto surface = LinuxWindowSurface {};
    auto events = WindowEvents {};

    return LinuxWindowState {surface, options, events}.appId;
}
} // namespace

auto tExplicitAppId = test("WindowAppId/explicitIdIsKept") = []
{
    const auto id = std::string {"com.example.explicit"};

    check(resolvedAppId({.appId = id}) == id);
};

auto tFallbackAppId = test("WindowAppId/noIdAnywhereFallsBackToEacp") = []
{
    check(eacp::Platform::getAppId().empty());
    check(resolvedAppId({}) == "eacp");
};
} // namespace WindowAppIdTests
