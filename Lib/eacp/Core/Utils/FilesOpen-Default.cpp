#include "FilesPlatform.h"

namespace eacp::Detail
{
bool openWithSystem(const FilePath& /*target*/)
{
    return false;
}

bool revealInFileManager(const FilePath& /*target*/)
{
    return false;
}

bool openUrlWithSystem(const std::string& /*url*/)
{
    return false;
}
} // namespace eacp::Detail
