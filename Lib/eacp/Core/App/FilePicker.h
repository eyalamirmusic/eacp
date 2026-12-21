#pragma once

#include "../Utils/Common.h"

namespace eacp::Apps
{
struct FilePickerOptions
{
    Vector<std::string> allowedExtensions;
    std::string title;
    std::string initialDirectory;
    bool allowMultiple = false;
};

// UI thread only; blocks. std::nullopt on cancel or where unsupported.
std::optional<std::string> chooseFile(const FilePickerOptions& options = {});

// UI thread only; blocks. Empty on cancel or where unsupported.
Vector<std::string> chooseFiles(const FilePickerOptions& options = {});

struct FileSaveOptions
{
    Vector<std::string> allowedExtensions;
    std::string suggestedName;
    std::string title;
    std::string initialDirectory;
};

// UI thread only; blocks. The path need not exist; overwrite is confirmed.
std::optional<std::string> chooseSaveFile(const FileSaveOptions& options = {});

// UI thread only; blocks.
std::optional<std::string> chooseDirectory();

using FileChosenCallback = std::function<void(const std::optional<std::string>&)>;
using FilesChosenCallback = std::function<void(const Vector<std::string>&)>;

// Call on the UI thread; return at once, and `onChosen` runs later on the UI
// thread, exactly once. On the web, call from inside a user gesture.
void chooseFileAsync(const FilePickerOptions& options, FileChosenCallback onChosen);
void chooseFilesAsync(const FilePickerOptions& options,
                      FilesChosenCallback onChosen);
void chooseSaveFileAsync(const FileSaveOptions& options,
                         FileChosenCallback onChosen);
void chooseDirectoryAsync(const FilePickerOptions& options,
                          FileChosenCallback onChosen);

enum class MediaKind
{
    images,
    videos,
    imagesAndVideos
};

struct MediaPickerOptions
{
    MediaKind kind = MediaKind::imagesAndVideos;
    bool allowMultiple = false;
};

// Call on the UI thread; `onChosen` runs on the UI thread, exactly once. On
// iOS the paths are temporary copies: move or copy them to keep them.
void chooseMediaAsync(const MediaPickerOptions& options,
                      FilesChosenCallback onChosen);

namespace Detail
{
void runChooserLater(std::function<std::optional<std::string>()> chooser,
                     FileChosenCallback onChosen);
void runFilesChooserLater(std::function<Vector<std::string>()> chooser,
                          FilesChosenCallback onChosen);

// Lower case.
Vector<std::string> imageFileExtensions();
Vector<std::string> videoFileExtensions();

FilePickerOptions mediaFileOptions(const MediaPickerOptions& options);
FilePickerOptions singleFileOptions(FilePickerOptions options);
std::optional<std::string> firstPath(const Vector<std::string>& paths);
} // namespace Detail
} // namespace eacp::Apps
