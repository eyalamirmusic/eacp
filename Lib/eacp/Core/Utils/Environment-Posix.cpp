#include "Environment.h"
#include "Environment-Posix.h"

#include "../Threads/Mutex.h"

#include <cstdlib>

// A C variable, so declared with C linkage: <unistd.h> declares it that way on
// Android and glibc, and a C++-linkage declaration ahead of it (two files sharing
// a unity batch) is an error. Apple's unistd.h does not declare it at all.
extern "C" char** environ;

namespace eacp
{
namespace
{
// setenv and unsetenv may reallocate environ, so a thread walking it while
// another writes reads freed memory. Every access eacp makes goes through this.
Threads::Mutex& getEnvironmentMutex()
{
    static auto mutex = Threads::Mutex {};
    return mutex;
}
} // namespace

std::optional<std::string> getEnv(std::string_view name)
{
    auto lock = Threads::ScopedLock {getEnvironmentMutex()};
    const auto* value = std::getenv(std::string {name}.c_str());
    if (value == nullptr)
        return std::nullopt;
    return std::string {value};
}

void setEnv(std::string_view name, std::string_view value)
{
    auto lock = Threads::ScopedLock {getEnvironmentMutex()};
    setenv(std::string {name}.c_str(), std::string {value}.c_str(), 1);
}

void unsetEnv(std::string_view name)
{
    auto lock = Threads::ScopedLock {getEnvironmentMutex()};
    unsetenv(std::string {name}.c_str());
}

Vector<std::string> copyEnvironmentEntries()
{
    auto lock = Threads::ScopedLock {getEnvironmentMutex()};
    auto entries = Vector<std::string> {};

    for (auto entry = environ; *entry != nullptr; ++entry)
        entries.push_back(*entry);

    return entries;
}

} // namespace eacp
