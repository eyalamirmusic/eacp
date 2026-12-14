#import <Photos/Photos.h>

#include "Share-Apple.h"

#include <eacp/Core/ObjC/Strings.h>
#include <eacp/Core/Threads/EventLoop.h>

// The Photos framework, the same on iOS and macOS: add-only access, asked for
// on the first save, then a PHAssetCreationRequest with the file as its one
// resource. Photos answers on a queue of its own; every answer is moved to the
// main thread before the callback sees it.

namespace eacp::Share::Detail
{
namespace
{
bool hasUsageDescription()
{
    id reason = [NSBundle.mainBundle
        objectForInfoDictionaryKey:@"NSPhotoLibraryAddUsageDescription"];

    return [reason isKindOfClass:[NSString class]]
           && ((NSString*) reason).length > 0;
}

bool mayAdd(PHAuthorizationStatus status)
{
    return status == PHAuthorizationStatusAuthorized
           || status == PHAuthorizationStatusLimited;
}

void onMainThread(const SaveToPhotosCallback& onFinished, SaveToPhotosResult result)
{
    Threads::callAsync([onFinished, result] { onFinished(result); });
}

PHAssetResourceType resourceTypeFor(PhotoKind kind)
{
    return kind == PhotoKind::video ? PHAssetResourceTypeVideo
                                    : PHAssetResourceTypePhoto;
}

void addToLibrary(const FilePath& file,
                  PhotoKind kind,
                  const SaveToPhotosCallback& onFinished)
{
    auto* url = [NSURL fileURLWithPath:Strings::toNSString(file.str())];
    auto type = resourceTypeFor(kind);
    auto callback = onFinished;

    [PHPhotoLibrary.sharedPhotoLibrary
        performChanges:^{
          auto* request = [PHAssetCreationRequest creationRequestForAsset];
          [request addResourceWithType:type fileURL:url options:nil];
        }
        completionHandler:^(BOOL success, NSError* error) {
          if (!success)
              LOG("Share: Photos refused the file: ", Strings::toStdString(error));

          onMainThread(callback,
                       success ? SaveToPhotosResult::saved
                               : SaveToPhotosResult::failed);
        }];
}
} // namespace

bool platformCanSaveToPhotos()
{
    return hasUsageDescription();
}

void saveToPhotosNative(const FilePath& file,
                        PhotoKind kind,
                        SaveToPhotosCallback onFinished)
{
    auto status =
        [PHPhotoLibrary authorizationStatusForAccessLevel:PHAccessLevelAddOnly];

    if (mayAdd(status))
    {
        addToLibrary(file, kind, onFinished);
        return;
    }

    if (status != PHAuthorizationStatusNotDetermined)
    {
        onFinished(SaveToPhotosResult::denied);
        return;
    }

    auto path = file;

    [PHPhotoLibrary
        requestAuthorizationForAccessLevel:PHAccessLevelAddOnly
                                   handler:^(PHAuthorizationStatus answer) {
                                     if (mayAdd(answer))
                                         addToLibrary(path, kind, onFinished);
                                     else
                                         onMainThread(onFinished,
                                                      SaveToPhotosResult::denied);
                                   }];
}
} // namespace eacp::Share::Detail
