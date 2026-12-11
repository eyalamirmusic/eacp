#pragma once

#include <eacp/Core/Process/Process.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/Core/Utils/Time.h>

#include <string_view>

// The IPC harnesses print a line once they are set up (holding the lock,
// listening); a test that acted before it would race process startup.
inline bool waitForOutput(const eacp::Processes::Process& harness,
                          std::string_view text)
{
    return eacp::Time::waitUntil(
        [&] { return eacp::Strings::contains(harness.output(), text); },
        eacp::Time::MS {5000});
}
