#include "FilePicker.h"

namespace eacp::Apps
{
void chooseMediaAsync(const MediaPickerOptions& options,
                      FilesChosenCallback onChosen)
{
    chooseFilesAsync(Detail::mediaFileOptions(options), std::move(onChosen));
}
} // namespace eacp::Apps
