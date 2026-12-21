#include "StdioCapture.h"

#include <eacp/Core/Utils/UniqueFd.h>

#include <cstdio>
#include <fcntl.h>
#include <unistd.h>

namespace StdioCapture
{
StdoutToFile::StdoutToFile(const std::string& file)
{
    std::fflush(stdout);
    savedFd = dup(STDOUT_FILENO);

    const auto fd = eacp::Posix::UniqueFd {
        open(file.c_str(), O_CREAT | O_WRONLY | O_TRUNC, 0644)};
    dup2(fd.get(), STDOUT_FILENO);
}

StdoutToFile::~StdoutToFile()
{
    std::fflush(stdout);
    dup2(savedFd, STDOUT_FILENO);
    close(savedFd);
}

eacp::Processes::ProcessOptions echoCommand(const std::string& text)
{
    return {"/bin/echo", {text}};
}

eacp::Processes::ProcessOptions echoThenLinger(const std::string& text)
{
    return {EACP_STDIO_LINGER_HARNESS, {text, eacp::Strings::toString(getpid())}};
}
} // namespace StdioCapture
