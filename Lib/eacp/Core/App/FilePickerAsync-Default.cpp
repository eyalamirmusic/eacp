#include "FilePicker.h"

namespace eacp::Apps
{
void chooseFilesAsync(const FilePickerOptions& options, FilesChosenCallback onChosen)
{
    Detail::runFilesChooserLater([options] { return chooseFiles(options); },
                                 std::move(onChosen));
}

void chooseSaveFileAsync(const FileSaveOptions& options, FileChosenCallback onChosen)
{
    Detail::runChooserLater([options] { return chooseSaveFile(options); },
                            std::move(onChosen));
}

void chooseDirectoryAsync(const FilePickerOptions&, FileChosenCallback onChosen)
{
    Detail::runChooserLater([] { return chooseDirectory(); }, std::move(onChosen));
}
} // namespace eacp::Apps
