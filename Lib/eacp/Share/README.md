# Share

Hands files to the rest of the system: the platform's share sheet, and the
user's photo library. Where there is no Downloads folder to write into, as on
iOS, these are how a file the app made (a recorded clip, an exported image)
reaches the user.

Both `shareAsync` and `saveToPhotosAsync` may be called from any thread. Each
answers through its callback exactly once, on the main thread, on a later turn
of the event loop, never from inside the call. A platform without the feature
answers `unsupported` rather than leaving out the symbol.

## Share sheet

`canShare()` is true on iOS (`UIActivityViewController`) and macOS
(`NSSharingServicePicker`).

```cpp
Share::ShareOptions options;
options.files = {clipPath};
options.text = "My clip";

auto origin = button.localPointToRoot({});
options.anchorView = button.getHost();
options.anchorBounds = button.getLocalBounds().withPosition(origin.x, origin.y);

Share::shareAsync(options, [](Share::ShareResult result) { ... });
```

Files are shared as files, so the destination (Save to Files, AirDrop,
Messages, Mail) receives the file itself rather than a link. `text` and `url`
go alongside the files or alone; empty ones are left out.

The anchor is what the sheet points at where it is a popover: on iPad, and the
picker menu on macOS. `anchorBounds` is in the view's own coordinates; empty
bounds mean the whole view. With no view, the iPad popover is centred over the
app's window without an arrow, and macOS anchors the picker to the key
window's content view. The view has to outlive the call's next turn.

iOS presents the sheet over the topmost view controller of the foreground
scene, retrying for a few seconds while a scene is still connecting or another
controller is mid-transition, and answers `failed` if it never can. On macOS,
`shared` comes once the chosen service says it has shared, which some services
never say, so do not hold anything up waiting for it.

Results:

- `shared`: the user picked a destination and it reported success.
- `cancelled`: the sheet was closed without a destination, or the one picked
  was backed out of.
- `failed`: nothing to share, a file that does not exist, nowhere to present
  from (headless included), or the destination reported an error.
- `unsupported`: `canShare()` is false.

## Saving to Photos

`canSaveToPhotos()` is true on iOS and macOS when the app's Info.plist has
`NSPhotoLibraryAddUsageDescription`; without it the system would end the app
the moment it asked. A sandboxed macOS app also needs the
`com.apple.security.personal-information.photos-library` entitlement.

The first `saveToPhotosAsync` asks the user for add-only access, with the usage
description as the reason; later calls get the answer they gave. The file is
copied into the library; the caller's stays where it is.

A file is an image or a video by its extension, case-insensitive: `.jpg`
`.jpeg` `.png` `.heic` `.heif` `.gif` `.tif` `.tiff` `.webp` `.bmp` are images,
`.mov` `.mp4` `.m4v` `.3gp` are videos.

Results:

- `saved`.
- `denied`: the user refused access, now or earlier (Settings, then Privacy,
  then Photos turns it back on), or a device policy restricts it.
- `failed`: the file does not exist or is neither an image nor a video, the
  app is headless, or the library refused the file.
- `unsupported`: `canSaveToPhotos()` is false.
