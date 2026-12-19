#include "FilePicker.h"

#include "../Utils/Logging.h"

namespace eacp::Apps
{
namespace
{
std::nullopt_t unsupportedPicker(std::string_view name)
{
    LOG(name, ": not supported on Android, which picks files through an activity");
    return std::nullopt;
}
} // namespace

Vector<std::string> chooseFiles(const FilePickerOptions&)
{
    unsupportedPicker("chooseFiles");
    return {};
}

std::optional<std::string> chooseSaveFile(const FileSaveOptions&)
{
    return unsupportedPicker("chooseSaveFile");
}

std::optional<std::string> chooseDirectory()
{
    return unsupportedPicker("chooseDirectory");
}
} // namespace eacp::Apps
