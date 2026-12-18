#include "Share.h"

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
