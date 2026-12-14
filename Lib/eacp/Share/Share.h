#pragma once

#include <eacp/Core/Utils/Common.h>
#include <eacp/Core/Utils/FilePath.h>
#include <eacp/Graphics/Primitives/Primitives.h>

namespace eacp::Graphics
{
class View;
}

// Handing files to the rest of the system: the platform's share sheet, and the
// user's photo library. Where there is no Downloads folder to write into, as
// on iOS, these are how a file the app made (a recorded clip, an exported
// image) reaches the user.
//
// Both answer through a callback on the main thread, exactly once, on a later
// turn of the event loop: never from inside the call, and never where the
// platform cannot do it, which answers `unsupported` instead of leaving out the
// symbol. Both may be called from any thread.
namespace eacp::Share
{
enum class ShareResult
{
    // The user picked a destination and it reported success.
    shared,

    // The sheet was closed without a destination being picked, or the one
    // picked was backed out of.
    cancelled,

    // Nothing to share, a file that does not exist, nowhere to present the
    // sheet from (headless included), or the destination reported an error.
    failed,

    // canShare() is false.
    unsupported
};

enum class SaveToPhotosResult
{
    saved,

    // The user refused the app access to add to the photo library, now or
    // earlier (Settings, then Privacy, then Photos turns it back on), or a
    // device policy restricts it.
    denied,

    // The file does not exist or is not an image or a video (judged by its
    // extension: see Detail::photoKindFor), the app is headless, or the
    // library refused the file.
    failed,

    // canSaveToPhotos() is false.
    unsupported
};

struct ShareOptions
{
    // Shared as files, so the destination receives the file itself (Save to
    // Files, AirDrop, Messages, Mail) rather than a link to it.
    Vector<FilePath> files;

    // Shared alongside the files, or alone. Empty is left out.
    std::string text;
    std::string url;

    // What the sheet points at where it is a popover rather than a full-screen
    // sheet: on iPad, and the picker menu on macOS. Bounds are in the view's
    // own coordinates; empty bounds mean the whole view. With no view, the
    // iPad popover is centred over the app's window without an arrow and
    // macOS anchors the picker to the key window's content view.
    //
    // A UI::Component's own bounds, for a share button:
    //
    //     auto origin = button.localPointToRoot({});
    //     options.anchorView = button.getHost();
    //     options.anchorBounds =
    //         button.getLocalBounds().withPosition(origin.x, origin.y);
    //
    // The view has to outlive the sheet's presentation (the call's next turn).
    Graphics::View* anchorView = nullptr;
    Graphics::Rect anchorBounds;
};

using ShareCallback = std::function<void(ShareResult result)>;
using SaveToPhotosCallback = std::function<void(SaveToPhotosResult result)>;

// Whether this platform has a share sheet eacp can show: iOS
// (UIActivityViewController) and macOS (NSSharingServicePicker). Elsewhere
// shareAsync answers `unsupported`.
bool canShare();

// Shows the platform's share sheet for `options` and reports how it ended.
// iOS presents it over the topmost view controller of the foreground scene,
// retrying for a few seconds while a scene is still connecting or another
// controller is mid-transition, and answers `failed` if it never can. macOS
// shows the sharing service picker by the anchor; `shared` comes once the
// chosen service says it has shared, which some services never say, so a
// caller should not hold anything up waiting for it.
void shareAsync(
    const ShareOptions& options, ShareCallback onFinished = [](ShareResult) {});

// Whether this app can add to the user's photo library: on iOS and macOS, when
// the app's Info.plist has NSPhotoLibraryAddUsageDescription (without it the
// system ends the app the moment it asks, so eacp does not ask). Elsewhere, or
// without the key, saveToPhotosAsync answers `unsupported`.
bool canSaveToPhotos();

// Adds an image or a video file to the user's photo library, through the
// Photos framework with add-only access: the first call asks the user, with
// the usage description as the reason, and later calls get the answer they
// gave. The file is copied in; the caller's stays where it is. A sandboxed
// macOS app also needs the com.apple.security.personal-information.photos-library
// entitlement.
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

// By extension, case-insensitive: .jpg .jpeg .png .heic .heif .gif .tif .tiff
// .webp .bmp are images, .mov .mp4 .m4v .3gp are videos.
PhotoKind photoKindFor(const FilePath& file);

// Why `options` cannot be shared, before any platform is asked: nothing to
// share at all, or a file that is not there. Nullopt when it can be.
std::optional<ShareResult> invalidShare(const ShareOptions& options);

// Why `file` cannot be saved to Photos before the library is asked.
std::optional<SaveToPhotosResult> invalidPhotoFile(const FilePath& file);

// The platform's half, on the main thread with validated arguments. Each calls
// `onFinished` once, on the main thread, possibly from inside the call.
bool platformCanShare();
void shareNative(const ShareOptions& options, ShareCallback onFinished);

bool platformCanSaveToPhotos();
void saveToPhotosNative(const FilePath& file,
                        PhotoKind kind,
                        SaveToPhotosCallback onFinished);
} // namespace Detail
} // namespace eacp::Share
