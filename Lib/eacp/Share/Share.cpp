#include "Share.h"

#include <eacp/Core/App/AppEnvironment.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Files.h>

#include <algorithm>
#include <array>
#include <string_view>

namespace eacp::Share
{
namespace
{
constexpr std::string_view imageExtensions[] = {".jpg",
                                                ".jpeg",
                                                ".png",
                                                ".heic",
                                                ".heif",
                                                ".gif",
                                                ".tif",
                                                ".tiff",
                                                ".webp",
                                                ".bmp"};

constexpr std::string_view videoExtensions[] = {".mov", ".mp4", ".m4v", ".3gp"};

template <typename List>
bool listed(const List& list, const std::string& extension)
{
    return std::find(std::begin(list), std::end(list), extension) != std::end(list);
}

bool isHeadless()
{
    return Apps::getAppEnvironment().headless;
}
} // namespace

Detail::PhotoKind Detail::photoKindFor(const FilePath& file)
{
    auto extension = Strings::toLower(file.extension());

    if (listed(imageExtensions, extension))
        return PhotoKind::image;

    if (listed(videoExtensions, extension))
        return PhotoKind::video;

    return PhotoKind::neither;
}

std::optional<ShareResult> Detail::invalidShare(const ShareOptions& options)
{
    if (options.files.empty() && options.text.empty() && options.url.empty())
        return ShareResult::failed;

    for (auto& file: options.files)
    {
        if (!Files::isFile(file))
            return ShareResult::failed;
    }

    return std::nullopt;
}

std::optional<SaveToPhotosResult> Detail::invalidPhotoFile(const FilePath& file)
{
    if (!Files::isFile(file) || photoKindFor(file) == PhotoKind::neither)
        return SaveToPhotosResult::failed;

    return std::nullopt;
}

bool canShare()
{
    return Detail::platformCanShare();
}

bool canSaveToPhotos()
{
    return Detail::platformCanSaveToPhotos();
}

void shareAsync(const ShareOptions& options, ShareCallback onFinished)
{
    Threads::callAsync(
        [options, onFinished]
        {
            if (!Detail::platformCanShare())
            {
                onFinished(ShareResult::unsupported);
                return;
            }

            if (auto invalid = Detail::invalidShare(options))
            {
                LOG("Share: nothing to share, or a file that is not there");
                onFinished(*invalid);
                return;
            }

            if (isHeadless())
            {
                onFinished(ShareResult::failed);
                return;
            }

            Detail::shareNative(options, onFinished);
        });
}

void saveToPhotosAsync(const FilePath& file, SaveToPhotosCallback onFinished)
{
    Threads::callAsync(
        [file, onFinished]
        {
            if (!Detail::platformCanSaveToPhotos())
            {
                onFinished(SaveToPhotosResult::unsupported);
                return;
            }

            if (auto invalid = Detail::invalidPhotoFile(file))
            {
                LOG("Share: not an image or a video file: ", file.str());
                onFinished(*invalid);
                return;
            }

            if (isHeadless())
            {
                onFinished(SaveToPhotosResult::failed);
                return;
            }

            Detail::saveToPhotosNative(file, Detail::photoKindFor(file), onFinished);
        });
}
} // namespace eacp::Share
