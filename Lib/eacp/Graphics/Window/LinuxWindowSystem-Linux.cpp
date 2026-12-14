#include "LinuxWindowSystem-Linux.h"

#include "WaylandDisplay-Linux.h"
#include "WaylandInput-Linux.h"
#include "X11Connection-Linux.h"
#include "X11Input-Linux.h"

#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Strings.h>

#include <string_view>

namespace eacp::Graphics
{
namespace
{
// Constant-initialised, so a static initialiser in another translation unit
// can set it whatever order the two run in.
bool linuxX11Preferred = false;

LinuxWindowSystem linuxWindowSystemNamed(std::string_view name)
{
    if (name == "wayland")
        return LinuxWindowSystem::Wayland;

    if (name == "x11")
        return LinuxWindowSystem::X11;

    return LinuxWindowSystem::None;
}

LinuxWindowSystem linuxChooseWindowSystem()
{
    if (Apps::getAppEnvironment().headless)
        return LinuxWindowSystem::None;

    const auto requested = Strings::toLower(getEnvValue("EACP_WINDOW_SYSTEM"));

    if (auto named = linuxWindowSystemNamed(requested);
        named != LinuxWindowSystem::None)
        return named;

    if (Platform::isDLL() || linuxX11Preferred)
        return LinuxWindowSystem::X11;

    return waylandCompositorIsReachable() ? LinuxWindowSystem::Wayland
                                          : LinuxWindowSystem::X11;
}

std::optional<LinuxOutput> waylandPrimaryOutput()
{
    auto* connection = waylandDisplay();

    if (connection == nullptr)
        return {};

    const auto* output = connection->getPrimaryOutput();

    if (output == nullptr)
        return {};

    auto size = output->logicalSize();

    // Announced, but not yet its mode.
    if (size.x <= 0.f || size.y <= 0.f)
        return {};

    return LinuxOutput {{output->position.x, output->position.y, size.x, size.y},
                        (float) output->scale,
                        output->refreshMilliHz};
}

// One scale, because X11 has one: Xft.dpi is a property of the display and
// not of an output. The frame RandR reports is pixels, and everything above
// here is points.
std::optional<LinuxOutput> x11PrimaryOutput()
{
    auto* connection = x11Connection();

    if (connection == nullptr)
        return {};

    auto output = connection->getPrimaryOutput();

    if (!output || output->frame.w <= 0.f || output->frame.h <= 0.f)
        return {};

    const auto scale = connection->getScale();
    const auto frame = Rect {output->frame.x / scale,
                             output->frame.y / scale,
                             output->frame.w / scale,
                             output->frame.h / scale};

    return LinuxOutput {frame, scale, output->refreshMilliHz};
}

// RFC 8089 with RFC 3986 escaping: a path with a space in it is not a URI.
std::string linuxFileUri(const std::string& path)
{
    auto uri = std::string {"file://"};

    for (auto character: path)
    {
        const auto byte = (unsigned char) character;
        const auto unreserved = Strings::isAsciiAlphanumeric(character)
                                || byte == '-' || byte == '_' || byte == '.'
                                || byte == '~' || byte == '/';

        if (unreserved)
        {
            uri += (char) byte;
            continue;
        }

        uri += Strings::format("%{:02X}", byte);
    }

    return uri;
}
} // namespace

LinuxWindowSystem linuxPreferredWindowSystem()
{
    static const auto preferred = linuxChooseWindowSystem();
    return preferred;
}

void linuxPreferX11(bool preferred)
{
    linuxX11Preferred = preferred;
}

std::optional<LinuxOutput> linuxPrimaryOutput()
{
    switch (linuxPreferredWindowSystem())
    {
        case LinuxWindowSystem::Wayland:
            return waylandPrimaryOutput();

        case LinuxWindowSystem::X11:
            return x11PrimaryOutput();

        case LinuxWindowSystem::None:
            break;
    }

    return {};
}

LinuxSeat* linuxSeat()
{
    switch (linuxPreferredWindowSystem())
    {
        case LinuxWindowSystem::Wayland:
            if (auto* connection = waylandDisplay())
                return connection->getInput();
            break;

        case LinuxWindowSystem::X11:
            if (auto* connection = x11Connection())
                return connection->getInput();
            break;

        case LinuxWindowSystem::None:
            break;
    }

    return nullptr;
}

LinuxWindowSurface* linuxPointerWindow()
{
    if (auto* seat = linuxSeat())
        return seat->getPointerWindow();

    return nullptr;
}

Point linuxPointerPosition()
{
    if (auto* seat = linuxSeat())
        return seat->getPointerPosition();

    return {};
}

void linuxRefreshCursor()
{
    if (auto* seat = linuxSeat())
        seat->refreshCursor();
}

void linuxViewFocused(bool) {}

void linuxInstallClipboard(LinuxWindowSystem system, Clipboard::Backend backend)
{
    if (system != linuxPreferredWindowSystem())
        return;

    Clipboard::setBackend(std::move(backend));
}

void linuxClearClipboard(LinuxWindowSystem system)
{
    if (system != linuxPreferredWindowSystem())
        return;

    Clipboard::clearBackend();
}

std::string linuxUriList(const Vector<std::string>& paths)
{
    auto list = std::string {};

    for (const auto& path: paths)
        list += linuxFileUri(path) + "\r\n";

    return list;
}

Vector<std::string> linuxPathsFromUriList(std::string_view list)
{
    constexpr auto scheme = std::string_view {"file://"};

    auto paths = Vector<std::string> {};

    for (const auto& line: Strings::split(list, '\n'))
    {
        const auto uri = Strings::trimmedView(line);

        if (uri.empty() || uri.front() == '#' || !uri.starts_with(scheme))
            continue;

        const auto rest = uri.substr(scheme.size());
        const auto slash = rest.find('/');

        if (slash == std::string_view::npos)
            continue;

        const auto host = rest.substr(0, slash);

        if (!host.empty() && host != "localhost")
            continue;

        paths.add(Strings::percentDecode(rest.substr(slash)));
    }

    return paths;
}
} // namespace eacp::Graphics
