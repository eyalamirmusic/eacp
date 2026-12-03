#include "Logging.h"
#include "Common.h"
#include <chrono>

#include "LoggingPlatform.h"
#include "../Threads/Mutex.h"

#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <set>
#include <sstream>
#include <system_error>

namespace eacp
{

namespace
{
struct LogState
{
    Threads::Mutex mutex;
    std::string filePath;
    std::ofstream file;
};

LogState& state()
{
    static auto instance = LogState {};
    return instance;
}

std::string timestamp()
{
    auto now = std::chrono::system_clock::now();
    auto time = std::chrono::system_clock::to_time_t(now);
    auto millis =
        std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch())
            .count()
        % 1000;

    auto tm = Detail::localTime(time);

    auto stream = std::ostringstream {};
    stream << std::put_time(&tm, "%H:%M:%S") << '.' << std::setfill('0')
           << std::setw(3) << millis;
    return stream.str();
}

} // namespace

void logMessage(std::string_view text)
{
    auto line = timestamp() + " | " + std::string {text};

    {
        auto guard = Threads::ScopedLock {state().mutex};
        std::cout << line << std::endl;

        if (state().file.is_open())
        {
            state().file << line << '\n';
            state().file.flush();
        }
    }

    Detail::platformDebugOutput(line);
}

void setLogFile(std::string_view path)
{
    auto guard = Threads::ScopedLock {state().mutex};

    if (state().file.is_open())
        state().file.close();

    state().filePath.assign(path);
    if (state().filePath.empty())
        return;

    auto fsPath = std::filesystem::path {state().filePath};
    if (fsPath.has_parent_path())
    {
        auto ec = std::error_code {};
        std::filesystem::create_directories(fsPath.parent_path(), ec);
    }

    state().file.open(state().filePath, std::ios::app);
}

std::string getLogFile()
{
    auto guard = Threads::ScopedLock {state().mutex};
    return state().filePath;
}

namespace Logging
{
struct OnceSet::Keys
{
    Threads::Mutex mutex;
    std::set<std::string, std::less<>> claimed;
};

OnceSet::OnceSet() = default;

bool OnceSet::claim(std::string_view key)
{
    auto guard = Threads::ScopedLock {keys->mutex};

    if (keys->claimed.contains(key))
        return false;

    keys->claimed.emplace(key);
    return true;
}
} // namespace Logging

} // namespace eacp
