#include "Logging.h"
#include "Common.h"

#include "LoggingPlatform.h"
#include "../Threads/Mutex.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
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

} // namespace

void logMessage(std::string_view text)
{
    auto line =
        Time::formatLocalTimeOfDay(Time::sinceEpoch()) + " | " + std::string {text};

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
