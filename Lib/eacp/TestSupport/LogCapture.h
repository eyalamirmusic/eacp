#pragma once

#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/Core/Utils/TemporaryFile.h>

#include <string>
#include <string_view>

namespace eacp::Testing
{
// Every line logged while it lives also lands in a file of its own, read back
// through read(), saw() and count(); the log file in force before is put back.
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
