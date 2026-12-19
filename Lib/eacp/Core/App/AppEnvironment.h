#pragma once

#include "../Utils/Common.h"

#include "../Utils/Environment.h"

namespace eacp::Apps
{

// Set before any Window or WebView is constructed.
struct AppEnvironment
{
    // Windows are created but never shown. Change it with setHeadless().
    bool headless = getEnvFlag("EACP_HEADLESS");

    // UTF-8, argv[0] first.
    Vector<std::string> commandLineArgs;
};

AppEnvironment& getAppEnvironment();

// argv[0] first; a null entry is empty.
Vector<std::string> utf8Arguments(int argc, const char* const* argv);

// Call once at startup, before the app is constructed.
void setCommandLineArgs(int argc, char* argv[]);

// Empty until setCommandLineArgs(), runConsole or run<T>(argc, argv).
const Vector<std::string>& commandLineArgs();

// Also exports EACP_HEADLESS for eacp copies in plugins loaded afterwards.
void setHeadless(bool headless);

} // namespace eacp::Apps
