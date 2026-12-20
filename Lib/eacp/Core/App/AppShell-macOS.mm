#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <Security/Security.h>

#include "AppShell.h"
#include "../ObjC/CFRef.h"
#include "../ObjC/Strings.h"
#include "../Utils/FilesPlatform.h"

#include <cstring>
#include <mach-o/dyld.h>

namespace eacp::Apps
{
static const auto distributionRequirement =
    CFSTR("anchor apple or (anchor apple generic and "
          "certificate leaf[field.1.2.840.113635.100.6.1.13] exists)");

static std::string currentExecutablePath()
{
    auto size = uint32_t {0};
    _NSGetExecutablePath(nullptr, &size);

    auto path = std::string(size, '\0');

    if (_NSGetExecutablePath(path.data(), &size) != 0)
        return {};

    path.resize(std::strlen(path.c_str()));
    return path;
}

bool isDistributionSigned()
{
    auto path = currentExecutablePath();

    if (path.empty())
        return false;

    auto url = CFRef(CFURLCreateFromFileSystemRepresentation(
        nullptr, (const UInt8*) path.c_str(), (CFIndex) path.size(), false));

    if (url.get() == nullptr)
        return false;

    SecStaticCodeRef codeRef = nullptr;

    if (SecStaticCodeCreateWithPath(url.get(), kSecCSDefaultFlags, &codeRef)
        != errSecSuccess)
        return false;

    auto code = CFRef(codeRef);
    SecRequirementRef requirementRef = nullptr;

    if (SecRequirementCreateWithString(distributionRequirement,
                                       kSecCSDefaultFlags,
                                       &requirementRef)
        != errSecSuccess)
        return false;

    auto requirement = CFRef(requirementRef);

    return SecStaticCodeCheckValidity(code.get(),
                                      kSecCSDoNotValidateResources,
                                      requirement.get())
           == errSecSuccess;
}

void setDockIconVisible(bool visible)
{
    [NSApp setActivationPolicy:visible ? NSApplicationActivationPolicyRegular
                                       : NSApplicationActivationPolicyAccessory];
}

void setAppBadge(const std::string& text)
{
    NSApp.dockTile.badgeLabel = text.empty() ? nil : Strings::toNSString(text);
}

void openExternalURL(const std::string& url)
{
    eacp::Detail::openUrlWithSystem(url);
}

void openURLInPlace(const std::string& url)
{
    openExternalURL(url);
}
} // namespace eacp::Apps
