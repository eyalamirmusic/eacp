#pragma once

#include <string_view>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

namespace eacp::Platform
{

enum class OS
{
    MacOS,
    iOS,
    Windows,
    Linux,
    Android,
    Web
};

constexpr OS current()
{
#if defined(_WIN32)
    return OS::Windows;
#elif defined(__APPLE__) && TARGET_OS_IPHONE
    return OS::iOS;
#elif defined(__APPLE__)
    return OS::MacOS;
#elif defined(__ANDROID__)
    return OS::Android;
#elif defined(__linux__)
    return OS::Linux;
#elif defined(__EMSCRIPTEN__)
    return OS::Web;
#else
#error "eacp::Platform: unsupported target platform"
#endif
}

constexpr bool isMac()
{
    return current() == OS::MacOS;
}

constexpr bool isIOS()
{
    return current() == OS::iOS;
}

constexpr bool isApple()
{
    return isMac() || isIOS();
}

constexpr bool isWindows()
{
    return current() == OS::Windows;
}

constexpr bool isAndroid()
{
    return current() == OS::Android;
}

// Desktop Linux only; code meaning the Vulkan backend asks isLinuxFamily().
constexpr bool isLinux()
{
    return current() == OS::Linux;
}

constexpr bool isLinuxFamily()
{
    return isLinux() || isAndroid();
}

constexpr bool isWeb()
{
    return current() == OS::Web;
}

// Decided at link time: true only when the executable links eacp-web-threads.
bool webHasThreads();

// False in a one-thread web executable, where Thread::start refuses.
inline bool hasThreads()
{
    if constexpr (isWeb())
        return webHasThreads();
    else
        return true;
}

// True on the web too, which has no processes, signals or dynamic libraries.
constexpr bool isPosix()
{
    return isApple() || isLinuxFamily() || isWeb();
}

constexpr std::string_view name()
{
    switch (current())
    {
        case OS::MacOS:
            return "macOS";
        case OS::iOS:
            return "iOS";
        case OS::Windows:
            return "Windows";
        case OS::Linux:
            return "Linux";
        case OS::Android:
            return "Android";
        case OS::Web:
            return "Web";
    }
    return "Unknown";
}

constexpr std::string_view architectureName()
{
#if defined(__aarch64__) || defined(_M_ARM64)
    return "arm64";
#elif defined(__wasm32__)
    return "wasm32";
#else
    return "x64";
#endif
}

// Per eacp copy: isDLL when this copy is a plugin in another process, unless
// the executable claims it with Plugins/ClaimCopy.h.
bool isStandalone();
bool isDLL();

// From the AppInfo.json eacp_set_gui_subsystem embeds; empty without one.
std::string_view getAppName();
std::string_view getCompanyName();
std::string_view getAppVersion();
std::string_view getAppId();

// getAppName() and the app's data folders follow it; empty undoes it.
void overrideAppName(std::string_view name);

std::string_view getAppNameOverride();

} // namespace eacp::Platform
