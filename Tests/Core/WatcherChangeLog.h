#pragma once

#include "Common.h"

#include <eacp/Core/Utils/FileWatcher.h>

// Every batch of changed files a FileWatcher or SourceWatcher reports, in order.
struct WatcherChangeLog
{
    eacp::Vector<eacp::Vector<eacp::FilePath>> calls;

    eacp::Files::FileWatcher::ChangedFunc recorder()
    {
        auto record = [this](const eacp::Vector<eacp::FilePath>& changed)
        { calls.add(changed); };
        return record;
    }

    bool waitForCalls(int count)
    {
        auto reached = [this, count] { return calls.size() >= count; };
        return eacp::Threads::runEventLoopUntil(reached, eacp::Time::MS {5000});
    }
};
