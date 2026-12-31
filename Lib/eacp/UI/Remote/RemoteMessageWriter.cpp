#include "RemoteMessageWriter.h"

#include <utility>

namespace eacp::UI
{
RemoteMessageWriter::RemoteMessageWriter(IPC::Messenger& messengerToUse)
    : messenger(messengerToUse)
{
    thread.start([this] { run(); });
}

RemoteMessageWriter::~RemoteMessageWriter()
{
    {
        auto lock = Threads::ScopedLock {mutex};
        stopping = true;
    }

    changed.notifyAll();
    thread.join();
}

void RemoteMessageWriter::write(std::string message)
{
    {
        auto lock = Threads::ScopedLock {mutex};
        waiting.add(std::move(message));
    }

    changed.notifyAll();
}

void RemoteMessageWriter::run()
{
    for (;;)
    {
        auto next = std::string {};

        {
            auto lock = Threads::ScopedLock {mutex};
            changed.wait(lock, [this] { return stopping || !waiting.empty(); });

            if (stopping)
                return;

            next = std::move(waiting.front());
            waiting.erase(waiting.begin());
        }

        messenger.send(next);
    }
}
} // namespace eacp::UI
