#import <UIKit/UIKit.h>

#include "FilePicker.h"
#include "FilePicker-Apple.h"
#include "Presenting-iOS.h"
#include "../ObjC/Strings.h"

@interface EACPDocumentPickerAnswer : EACPPickerAnswer <UIDocumentPickerDelegate>
@end

@implementation EACPDocumentPickerAnswer
- (void)documentPicker:(UIDocumentPickerViewController*)controller
    didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls
{
    [self answer:eacp::Apps::Detail::pathsFrom(urls)];
}

- (void)documentPickerWasCancelled:(UIDocumentPickerViewController*)controller
{
    [self answer:eacp::Vector<std::string> {}];
}
@end

namespace eacp::Apps
{
static UIDocumentPickerViewController*
    makeDocumentPicker(const FilePickerOptions& options,
                       EACPDocumentPickerAnswer* answer)
{
    auto* types = Detail::documentTypesFor(options.allowedExtensions);
    auto* picker = [[UIDocumentPickerViewController alloc]
        initForOpeningContentTypes:types
                            asCopy:YES];

    picker.allowsMultipleSelection = options.allowMultiple ? YES : NO;
    picker.delegate = answer;

    if (! options.initialDirectory.empty())
        picker.directoryURL =
            [NSURL fileURLWithPath:Strings::toNSString(options.initialDirectory)
                       isDirectory:YES];

    return picker;
}

Vector<std::string> chooseFiles(const FilePickerOptions&)
{
    return {};
}

void chooseFilesAsync(const FilePickerOptions& options,
                      FilesChosenCallback onChosen)
{
    auto* answer =
        [[EACPDocumentPickerAnswer alloc] initWithCallback:std::move(onChosen)];

    Detail::presentPicker(makeDocumentPicker(options, answer), answer);
}

void chooseSaveFileAsync(const FileSaveOptions& options, FileChosenCallback onChosen)
{
    Detail::runChooserLater([options] { return chooseSaveFile(options); },
                            std::move(onChosen));
}

void chooseDirectoryAsync(const FilePickerOptions&, FileChosenCallback onChosen)
{
    Detail::runChooserLater([] { return chooseDirectory(); }, std::move(onChosen));
}

std::optional<std::string> chooseSaveFile(const FileSaveOptions&)
{
    return std::nullopt;
}

std::optional<std::string> chooseDirectory()
{
    return std::nullopt;
}
} // namespace eacp::Apps
