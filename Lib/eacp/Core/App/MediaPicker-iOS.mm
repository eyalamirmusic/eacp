#import <PhotosUI/PhotosUI.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "FilePicker.h"
#include "Presenting-iOS.h"

namespace eacp::Apps
{
static PHPickerFilter* filterFor(MediaKind kind)
{
    switch (kind)
    {
        case MediaKind::images:
            return [PHPickerFilter imagesFilter];
        case MediaKind::videos:
            return [PHPickerFilter videosFilter];
        case MediaKind::imagesAndVideos:
            break;
    }

    return [PHPickerFilter anyFilterMatchingSubfilters:@[
        [PHPickerFilter imagesFilter], [PHPickerFilter videosFilter]
    ]];
}

static PHPickerConfiguration* configurationFor(const MediaPickerOptions& options)
{
    auto* configuration = [[PHPickerConfiguration alloc] init];
    configuration.filter = filterFor(options.kind);
    configuration.selectionLimit = options.allowMultiple ? 0 : 1;
    configuration.selection = PHPickerConfigurationSelectionOrdered;

    configuration.preferredAssetRepresentationMode =
        PHPickerConfigurationAssetRepresentationModeCurrent;

    return configuration;
}

static NSString* mediaTypeOf(NSItemProvider* provider)
{
    for (NSString* identifier in provider.registeredTypeIdentifiers)
    {
        auto* type = [UTType typeWithIdentifier:identifier];

        if ([type conformsToType:UTTypeImage] || [type conformsToType:UTTypeMovie])
            return identifier;
    }

    return nil;
}

static NSString* fileNameFor(NSItemProvider* provider, NSURL* loaded)
{
    auto* suggested = provider.suggestedName;
    auto* extension = loaded.pathExtension;

    if (suggested.length == 0 || extension.length == 0)
        return loaded.lastPathComponent;

    auto* safeName = [suggested stringByReplacingOccurrencesOfString:@"/"
                                                          withString:@"_"];
    return [safeName stringByAppendingPathExtension:extension];
}

static NSURL* copyToTemporaryFolder(NSURL* loaded, NSItemProvider* provider)
{
    auto* manager = NSFileManager.defaultManager;
    auto* folder = [[NSURL fileURLWithPath:NSTemporaryDirectory() isDirectory:YES]
        URLByAppendingPathComponent:[NSString
                                        stringWithFormat:@"eacp-picked-media/%@",
                                                         NSUUID.UUID.UUIDString]
                        isDirectory:YES];

    if (! [manager createDirectoryAtURL:folder
            withIntermediateDirectories:YES
                             attributes:nil
                                  error:nil])
        return nil;

    auto* destination = [folder URLByAppendingPathComponent:fileNameFor(provider, loaded)
                                                isDirectory:NO];

    if (! [manager copyItemAtURL:loaded toURL:destination error:nil])
        return nil;

    return destination;
}

// `onChosen` runs on the main thread once every item is copied.
static void copyPickedItems(NSArray<PHPickerResult*>* results,
                            EACPPickerAnswer* answer)
{
    auto* copied = [NSMutableArray<id> arrayWithCapacity:results.count];
    auto* group = dispatch_group_create();

    for (NSUInteger index = 0; index < results.count; ++index)
        [copied addObject:NSNull.null];

    for (NSUInteger index = 0; index < results.count; ++index)
    {
        auto* provider = results[index].itemProvider;
        auto* type = mediaTypeOf(provider);

        if (type == nil)
            continue;

        dispatch_group_enter(group);

        [provider loadFileRepresentationForTypeIdentifier:type
                                        completionHandler:^(NSURL* loaded, NSError*) {
                                          auto* destination =
                                              loaded != nil
                                                  ? copyToTemporaryFolder(loaded,
                                                                          provider)
                                                  : nil;

                                          if (destination != nil)
                                          {
                                              @synchronized(copied)
                                              {
                                                  copied[index] = destination;
                                              }
                                          }

                                          dispatch_group_leave(group);
                                        }];
    }

    dispatch_group_notify(group, dispatch_get_main_queue(), ^{
      auto paths = Vector<std::string> {};

      for (id item in copied)
      {
          if ([item isKindOfClass:[NSURL class]])
              paths.add(std::string(((NSURL*) item).fileSystemRepresentation));
      }

      [answer answer:paths];
    });
}
} // namespace eacp::Apps

@interface EACPMediaPickerAnswer : EACPPickerAnswer <PHPickerViewControllerDelegate>
@end

@implementation EACPMediaPickerAnswer
- (void)picker:(PHPickerViewController*)picker
    didFinishPicking:(NSArray<PHPickerResult*>*)results
{
    [picker dismissViewControllerAnimated:YES completion:nil];
    eacp::Apps::copyPickedItems(results, self);
}
@end

namespace eacp::Apps
{
void chooseMediaAsync(const MediaPickerOptions& options,
                      FilesChosenCallback onChosen)
{
    auto* answer =
        [[EACPMediaPickerAnswer alloc] initWithCallback:std::move(onChosen)];

    auto* picker =
        [[PHPickerViewController alloc] initWithConfiguration:configurationFor(options)];
    picker.delegate = answer;

    Detail::presentPicker(picker, answer);
}
} // namespace eacp::Apps
