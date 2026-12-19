#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include "FilePicker.h"
#include "FilePicker-Apple.h"
#include "../ObjC/Strings.h"

namespace eacp::Apps
{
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

// The block retains the panel until AppKit calls it on the main thread.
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
