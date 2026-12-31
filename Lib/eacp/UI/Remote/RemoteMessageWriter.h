#pragma once

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Containers.h>
#include <eacp/Network/IPC/Messenger.h>

#include <string>

namespace eacp::UI
{
// Messenger::send on a thread of its own, so that a peer that stopped reading
// blocks that thread and never the caller. What waits is not bounded here.
class RemoteMessageWriter
{
public:
    // `messengerToUse` must outlive the writer.
    explicit RemoteMessageWriter(IPC::Messenger& messengerToUse);

    // Drops what has not been sent. Waits for a send that is blocked, so end the
    // peer first.
    ~RemoteMessageWriter();

    RemoteMessageWriter(const RemoteMessageWriter&) = delete;
    RemoteMessageWriter& operator=(const RemoteMessageWriter&) = delete;

    void write(std::string message);

private:
    void run();

    IPC::Messenger& messenger;

    Threads::Mutex mutex;
    Threads::ConditionVariable changed;
    Vector<std::string> waiting;
    bool stopping = false;

    Threads::Thread thread {{.name = "RemoteView Writer"}};
};
} // namespace eacp::UI
