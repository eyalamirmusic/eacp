#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <Security/Security.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "App.h"
#include "FilePicker-Apple.h"
#include "../ObjC/CFRef.h"
#include "../ObjC/ObjC.h"
#include "../ObjC/Strings.h"
#include "../Utils/FilesPlatform.h"

#include <cstring>
#include <mach-o/dyld.h>

namespace eacp::Apps
{
// "Apple-issued" (anchor apple: App Store + system binaries) or Developer ID
// (the leaf marker OID Apple stamps into Developer ID Application certs).
// Plain "anchor apple generic" would be too loose — Xcode development
// certificates chain to it too, and those are dev builds.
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

    // Validates the signature against the requirement without enforcing
    // expiry or online revocation (see App.h). Resources are skipped too: the
    // question is who signed this binary, not whether the bundle is intact —
    // and hashing every bundle resource on each call would be slow.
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

namespace
{
bool s_systemIsPoweringOff = false;
} // namespace

bool isSystemPoweringOff()
{
    return s_systemIsPoweringOff;
}

// The notification is the only thing that separates a logout from the user
// quitting this app on purpose: Dock ▸ Quit and a scripted `quit` arrive as
// the very same kAEQuitApplication a logout sends, so reading the Apple Event
// would silently exempt the Dock's menu item — one of the gestures a
// tray-resident app most needs to answer for itself.
void Detail::observeSystemPowerOff()
{
    static auto observer = ObjC::Ptr<NSObject>(
        [NSWorkspace.sharedWorkspace.notificationCenter
            addObserverForName:NSWorkspaceWillPowerOffNotification
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification*) { s_systemIsPoweringOff = true; }],
        ObjC::RetainMode {});
    (void) observer;
}

void openExternalURL(const std::string& url)
{
    eacp::Detail::openUrlWithSystem(url);
}

static void applyTitleAndDirectory(NSSavePanel* panel,
                                   const std::string& title,
                                   const std::string& initialDirectory)
{
    if (! title.empty())
        panel.message = Strings::toNSString(title);

    if (! initialDirectory.empty())
        panel.directoryURL =
            [NSURL fileURLWithPath:Strings::toNSString(initialDirectory)
                       isDirectory:YES];
}

static NSOpenPanel* makeOpenPanel(const FilePickerOptions& options, bool pickFolders)
{
    auto* panel = [NSOpenPanel openPanel];
    panel.canChooseFiles = pickFolders ? NO : YES;
    panel.canChooseDirectories = pickFolders ? YES : NO;
    panel.allowsMultipleSelection =
        ! pickFolders && options.allowMultiple ? YES : NO;
    panel.resolvesAliases = YES;

    if (! pickFolders && ! options.allowedExtensions.empty())
        panel.allowedContentTypes =
            Detail::contentTypesFor(options.allowedExtensions);

    applyTitleAndDirectory(panel, options.title, options.initialDirectory);

    return panel;
}

static NSSavePanel* makeSavePanel(const FileSaveOptions& options)
{
    auto* panel = [NSSavePanel savePanel];
    panel.canCreateDirectories = YES;
    // The panel's own overwrite confirmation is the only one there is — the
    // caller writes the returned path unconditionally.
    panel.extensionHidden = NO;

    if (! options.allowedExtensions.empty())
        panel.allowedContentTypes =
            Detail::contentTypesFor(options.allowedExtensions);

    if (! options.suggestedName.empty())
        panel.nameFieldStringValue = Strings::toNSString(options.suggestedName);

    applyTitleAndDirectory(panel, options.title, options.initialDirectory);

    return panel;
}

static std::optional<std::string> pathFrom(NSURL* url)
{
    if (url == nil)
        return std::nullopt;

    return std::string(url.fileSystemRepresentation);
}

static std::optional<std::string> chosenPath(NSOpenPanel* panel,
                                             NSModalResponse response)
{
    if (response != NSModalResponseOK)
        return std::nullopt;

    return pathFrom(panel.URLs.firstObject);
}

static std::optional<std::string> chosenPath(NSSavePanel* panel,
                                             NSModalResponse response)
{
    if (response != NSModalResponseOK)
        return std::nullopt;

    return pathFrom(panel.URL);
}

static Vector<std::string> chosenPaths(NSOpenPanel* panel, NSModalResponse response)
{
    if (response != NSModalResponseOK)
        return {};

    return Detail::pathsFrom(panel.URLs);
}

Vector<std::string> chooseFiles(const FilePickerOptions& options)
{
    auto* panel = makeOpenPanel(options, false);
    return chosenPaths(panel, [panel runModal]);
}

std::optional<std::string> chooseSaveFile(const FileSaveOptions& options)
{
    auto* panel = makeSavePanel(options);
    return chosenPath(panel, [panel runModal]);
}

std::optional<std::string> chooseDirectory()
{
    auto* panel = makeOpenPanel({}, true);
    return chosenPath(panel, [panel runModal]);
}

// beginWithCompletionHandler: rather than a sheet, since a plugin's view may
// have no window of its own to hang one off. The block keeps the panel alive
// until it answers, and AppKit calls it on the main thread.
static void beginOpenPanel(NSOpenPanel* panel, FileChosenCallback onChosen)
{
    [panel beginWithCompletionHandler:^(NSModalResponse response) {
      onChosen(chosenPath(panel, response));
    }];
}

void chooseFilesAsync(const FilePickerOptions& options,
                      FilesChosenCallback onChosen)
{
    auto* panel = makeOpenPanel(options, false);

    [panel beginWithCompletionHandler:^(NSModalResponse response) {
      onChosen(chosenPaths(panel, response));
    }];
}

void chooseDirectoryAsync(const FilePickerOptions& options,
                          FileChosenCallback onChosen)
{
    beginOpenPanel(makeOpenPanel(options, true), std::move(onChosen));
}

void chooseSaveFileAsync(const FileSaveOptions& options, FileChosenCallback onChosen)
{
    auto* panel = makeSavePanel(options);

    [panel beginWithCompletionHandler:^(NSModalResponse response) {
      onChosen(chosenPath(panel, response));
    }];
}
} // namespace eacp::Apps
