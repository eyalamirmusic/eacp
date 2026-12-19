#pragma once

#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/Core/Utils/TemporaryFile.h>

#include <string>
#include <string_view>

namespace eacp::Testing
{
// Captures the log while it lives, then restores the previous log file.
class LogCapture
{
public:
    LogCapture() { eacp::setLogFile(file.path().str()); }

    ~LogCapture() { eacp::setLogFile(previous); }

    LogCapture(const LogCapture&) = delete;
    LogCapture& operator=(const LogCapture&) = delete;

    std::string read() const { return eacp::Files::readFile(file.path()); }

    bool saw(std::string_view text) const
    {
        return eacp::Strings::contains(read(), text);
    }

    int count(std::string_view text) const
    {
        return eacp::Strings::countOccurrences(read(), text);
    }

private:
    std::string previous = eacp::getLogFile();
    eacp::TemporaryFile file {".log"};
};
} // namespace eacp::Testing
