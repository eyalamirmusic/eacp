#pragma once

#include <eacp/Core/Utils/Containers.h>
#include <eacp/Core/Utils/UniqueHandle-Windows.h>

#include <tlhelp32.h>

// The ids of every thread this process has right now; empty if the snapshot
// could not be taken.
inline eacp::Vector<DWORD> threadsOfThisProcess()
{
    auto threads = eacp::Vector<DWORD> {};
    auto snapshot =
        eacp::Windows::UniqueHandle {CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0)};

    if (!snapshot)
        return threads;

    auto entry = THREADENTRY32 {};
    entry.dwSize = sizeof(entry);
    auto self = GetCurrentProcessId();

    for (auto more = Thread32First(snapshot.get(), &entry); more;
         more = Thread32Next(snapshot.get(), &entry))
    {
        if (entry.th32OwnerProcessID == self)
            threads.add(entry.th32ThreadID);
    }

    return threads;
}
