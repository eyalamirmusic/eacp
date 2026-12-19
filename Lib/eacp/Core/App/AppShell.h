#pragma once

#include <string>

namespace eacp::Apps
{
// For a local file or folder use Files::openWithSystem.
void openExternalURL(const std::string& url);

// Call early, e.g. from the app struct's constructor. No-op off macOS.
void setDockIconVisible(bool visible);

// An empty string clears it. On Windows, a no-op until a top-level window
// exists. No-op on Linux and iOS.
void setAppBadge(const std::string& text);

// False for local, ad-hoc and development-signed builds, and on Linux.
bool isDistributionSigned();
} // namespace eacp::Apps
