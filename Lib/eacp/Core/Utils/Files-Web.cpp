#include "Files.h"
#include "FilesPlatform.h"

#include <filesystem>

extern "C"
{
    int eacp_web_script_path(char* buffer, int capacity);
}

namespace eacp
{
namespace
{
std::string readScriptPath()
{
    auto path = std::string(
        static_cast<std::size_t>(eacp_web_script_path(nullptr, 0)), '\0');
    eacp_web_script_path(path.data(), static_cast<int>(path.size()) + 1);
    return path;
}
} // namespace

namespace Files
{
FilePath executablePath()
{
    static const auto path = readScriptPath();
    return FilePath {path};
}

FilePath resourcesDirectory()
{
    auto executable = executablePath();
    return executable.empty() ? FilePath {} : executable.parentDirectory();
}
} // namespace Files

namespace Detail
{
std::string bundleResourcePath(const std::string& /*filename*/)
{
    return {};
}

bool hasHiddenAttribute(const std::filesystem::path& /*path*/)
{
    return false;
}

std::error_code replaceFile(const std::filesystem::path& from,
                            const std::filesystem::path& to)
{
    auto error = std::error_code {};
    std::filesystem::rename(from, to, error);
    return error;
}
} // namespace Detail
} // namespace eacp
