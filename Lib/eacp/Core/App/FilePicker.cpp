#include "FilePicker.h"
#include "../Threads/EventLoop.h"

namespace eacp::Apps
{
namespace Detail
{
void runChooserLater(std::function<std::optional<std::string>()> chooser,
                     FileChosenCallback onChosen)
{
    Threads::callAsync(
        [chooseFile = std::move(chooser), notifyChosen = std::move(onChosen)]
        { notifyChosen(chooseFile()); });
}

void runFilesChooserLater(std::function<Vector<std::string>()> chooser,
                          FilesChosenCallback onChosen)
{
    Threads::callAsync(
        [chooseFiles = std::move(chooser), notifyChosen = std::move(onChosen)]
        { notifyChosen(chooseFiles()); });
}

Vector<std::string> imageFileExtensions()
{
    return {
        "jpg", "jpeg", "png", "heic", "heif", "gif", "tif", "tiff", "bmp", "webp"};
}

Vector<std::string> videoFileExtensions()
{
    return {"mov", "mp4", "m4v", "avi", "mkv", "webm"};
}

FilePickerOptions mediaFileOptions(const MediaPickerOptions& options)
{
    auto fileOptions = FilePickerOptions {};
    fileOptions.allowMultiple = options.allowMultiple;

    if (options.kind != MediaKind::videos)
        fileOptions.allowedExtensions.addFrom(imageFileExtensions());

    if (options.kind != MediaKind::images)
        fileOptions.allowedExtensions.addFrom(videoFileExtensions());

    return fileOptions;
}

FilePickerOptions singleFileOptions(FilePickerOptions options)
{
    options.allowMultiple = false;
    return options;
}

std::optional<std::string> firstPath(const Vector<std::string>& paths)
{
    if (paths.empty())
        return std::nullopt;

    return paths[0];
}
} // namespace Detail

std::optional<std::string> chooseFile(const FilePickerOptions& options)
{
    return Detail::firstPath(chooseFiles(Detail::singleFileOptions(options)));
}

void chooseFileAsync(const FilePickerOptions& options, FileChosenCallback onChosen)
{
    chooseFilesAsync(
        Detail::singleFileOptions(options),
        [notifyChosen = std::move(onChosen)](const Vector<std::string>& paths)
        { notifyChosen(Detail::firstPath(paths)); });
}
} // namespace eacp::Apps
