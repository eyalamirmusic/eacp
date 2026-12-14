#include "App.h"

// Where there is no photo library to pick from, the file chooser filtered to
// image and video files stands in for one. iOS has its own in
// MediaPicker-iOS.mm.

namespace eacp::Apps
{
void chooseMediaAsync(const MediaPickerOptions& options,
                      FilesChosenCallback onChosen)
{
    chooseFilesAsync(Detail::mediaFileOptions(options), std::move(onChosen));
}
} // namespace eacp::Apps
