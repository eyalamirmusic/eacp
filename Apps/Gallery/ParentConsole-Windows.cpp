#include "ParentConsole.h"

#include <eacp/Core/Utils/WinInclude.h>

#include <cstdio>

namespace eacp::Gallery
{
namespace
{
bool hasStandardHandle(DWORD which)
{
    auto handle = GetStdHandle(which);
    return handle != nullptr && handle != INVALID_HANDLE_VALUE;
}

void reopenOnConsole(std::FILE* stream)
{
    auto* reopened = static_cast<std::FILE*>(nullptr);
    freopen_s(&reopened, "CONOUT$", "w", stream);
}
} // namespace

void useParentConsole()
{
    auto needsOutput = !hasStandardHandle(STD_OUTPUT_HANDLE);
    auto needsError = !hasStandardHandle(STD_ERROR_HANDLE);

    if (!needsOutput && !needsError)
        return;

    if (GetConsoleWindow() == nullptr && !AttachConsole(ATTACH_PARENT_PROCESS))
        return;

    if (needsOutput)
        reopenOnConsole(stdout);

    if (needsError)
        reopenOnConsole(stderr);
}
} // namespace eacp::Gallery
