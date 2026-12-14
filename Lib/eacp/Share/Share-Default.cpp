#include "Share.h"

// Where there is neither a share sheet nor a photo library eacp reaches:
// Windows, Linux, Android and the web. Share.cpp answers `unsupported` before
// either native call is reached; they answer the same if one ever is.

namespace eacp::Share::Detail
{
bool platformCanShare()
{
    return false;
}

void shareNative(const ShareOptions&, ShareCallback onFinished)
{
    onFinished(ShareResult::unsupported);
}

bool platformCanSaveToPhotos()
{
    return false;
}

void saveToPhotosNative(const FilePath&, PhotoKind, SaveToPhotosCallback onFinished)
{
    onFinished(SaveToPhotosResult::unsupported);
}
} // namespace eacp::Share::Detail
