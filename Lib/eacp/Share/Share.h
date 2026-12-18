#pragma once

#include <eacp/Core/Utils/Common.h>
#include <eacp/Core/Utils/FilePath.h>
#include <eacp/Graphics/Primitives/Primitives.h>

namespace eacp::Graphics
{
class View;
}

namespace eacp::Share
{
enum class ShareResult
{
    shared,
    cancelled,
    failed,
    unsupported
};

enum class SaveToPhotosResult
{
    saved,
    denied,
    failed,
    unsupported
};

struct ShareOptions
{
    Vector<FilePath> files;
    std::string text;
    std::string url;

    // Popover anchor on iPad and macOS; bounds in the view's own coordinates,
    // empty for the whole view. The view must outlive the call's next turn.
    Graphics::View* anchorView = nullptr;
    Graphics::Rect anchorBounds;
};

using ShareCallback = std::function<void(ShareResult result)>;
using SaveToPhotosCallback = std::function<void(SaveToPhotosResult result)>;

bool canShare();

// Any thread. Calls `onFinished` once, on the main thread, on a later turn.
void shareAsync(
    const ShareOptions& options, ShareCallback onFinished = [](ShareResult) {});

// Needs NSPhotoLibraryAddUsageDescription in the app's Info.plist.
bool canSaveToPhotos();

// Any thread. Calls `onFinished` once, on the main thread, on a later turn.
void saveToPhotosAsync(
    const FilePath& file,
    SaveToPhotosCallback onFinished = [](SaveToPhotosResult) {});

namespace Detail
{
enum class PhotoKind
{
    image,
    video,
    neither
};

PhotoKind photoKindFor(const FilePath& file);

std::optional<ShareResult> invalidShare(const ShareOptions& options);
std::optional<SaveToPhotosResult> invalidPhotoFile(const FilePath& file);

// Main thread. Each calls `onFinished` once, possibly from inside the call.
bool platformCanShare();
void shareNative(const ShareOptions& options, ShareCallback onFinished);

bool platformCanSaveToPhotos();
void saveToPhotosNative(const FilePath& file,
                        PhotoKind kind,
                        SaveToPhotosCallback onFinished);
} // namespace Detail
} // namespace eacp::Share
