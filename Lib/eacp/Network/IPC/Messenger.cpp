#include "Messenger.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/Thread.h>

#include <atomic>
#include <cstdint>

namespace eacp::IPC
{
namespace
{
// A dial retries this often while nobody serves the name; the wait between
// attempts ends the moment the Messenger is destroyed.
constexpr auto dialRetry = Time::MS {25};

// The destructor interrupts the acceptor, so this only bounds a wake-up a
// platform loses.
constexpr auto acceptSlice = Time::MS {200};
constexpr auto interruptRetry = Time::MS {5};

// A frame is a 32-bit little-endian byte count, then that many bytes. The
// prefix is what frees payloads to carry anything - newlines, NULs, whole
// files.
constexpr auto headerSize = 4;

// Refuses lengths no honest peer would send, so a framing bug surfaces as
// an error instead of a gigabyte allocation.
constexpr auto maxMessageSize = 1 << 30;

Array<char, headerSize> encodeHeader(int size)
{
    auto header = Array<char, headerSize> {};

    for (auto index = 0; index < headerSize; ++index)
        header[index] = (char) ((size >> (index * 8)) & 0xff);

    return header;
}

std::uint32_t decodeLength(const std::string& header)
{
    auto size = std::uint32_t {0};

    for (auto index = 0; index < headerSize; ++index)
        size |= (std::uint32_t) (unsigned char) header[(std::size_t) index]
                << (index * 8);

    return size;
}

// Fills result with exactly count bytes, sized once and written in place;
// false means the stream ended first, leaving what did arrive in result.
bool receiveExactly(Channel& channel, int count, std::string& result)
{
    result.resize((std::size_t) count);
    auto received = 0;

    while (received < count)
    {
        auto chunk = channel.receive(result.data() + received, count - received);

        if (chunk == 0)
        {
            result.resize((std::size_t) received);
            return false;
        }

        received += chunk;
    }

    return true;
}

// One whole message, or nullopt when the stream ended cleanly between
// frames. A stream that ends mid-frame throws, like any other broken read.
std::optional<std::string> receiveFrame(Channel& channel)
{
    auto header = std::string {};

    if (!receiveExactly(channel, headerSize, header))
    {
        if (header.empty())
            return std::nullopt;

        throw Error("peer closed the channel mid-message");
    }

    auto length = decodeLength(header);

    if (length > (std::uint32_t) maxMessageSize)
        throw Error("peer sent an implausible message length");

    auto message = std::string {};

    if (!receiveExactly(channel, (int) length, message))
        throw Error("peer closed the channel mid-message");

    return message;
}
} // namespace

// Shared with every delivery queued onto the main thread: a delivery that
// fires after the Messenger died still finds the stop flag (and backs off)
// instead of dangling. The mutex guards the channel's existence for
// senders; the reader uses it without locking, which the Channel's
// one-sender-one-receiver contract allows.
struct Messenger::Impl
{
    std::string name;
    Time::MS timeout {};

    Threads::Mutex mutex;
    std::optional<Channel> channel;

    std::atomic<bool> stop = false;
    std::atomic<bool> workerDone = false;
    Threads::Thread worker {{.name = "IPC Messenger"}};

    Threads::Mutex stopMutex;
    Threads::ConditionVariable stopSignal;

    void requestStop()
    {
        {
            auto guard = Threads::ScopedLock {stopMutex};
            stop = true;
        }

        stopSignal.notifyAll();
    }

    void waitBeforeRetrying(Time::MS interval)
    {
        auto guard = Threads::ScopedLock {stopMutex};
        auto stopped = [this] { return stop.load(); };
        stopSignal.waitFor(guard, interval, stopped);
    }
};

Messenger::Messenger(std::string_view name, Time::MS timeout)
    : impl(std::make_shared<Impl>())
{
    impl->name = std::string {name};
    impl->timeout = timeout;
    begin();
}

Messenger::Messenger(Channel connectedChannel)
    : impl(std::make_shared<Impl>())
{
    impl->channel.emplace(std::move(connectedChannel));
}

Messenger::~Messenger()
{
    impl->requestStop();

    // Interrupt until the reader acknowledges: on POSIX the first pass
    // wakes it for good; on Windows a cancel only reaches a read already
    // in flight, so keep knocking (see Channel::interrupt).
    while (impl->worker.isJoinable() && !impl->workerDone)
    {
        {
            auto guard = Threads::ScopedLock {impl->mutex};

            if (impl->channel)
                impl->channel->interrupt();
        }

        Time::sleep(interruptRetry);
    }

    impl->worker.join();
}

void Messenger::begin()
{
    impl->worker.start([this] { work(); });
}

bool Messenger::finished() const
{
    return impl->workerDone;
}

bool Messenger::isConnected() const
{
    auto guard = Threads::ScopedLock {impl->mutex};
    return impl->channel && impl->channel->isOpen();
}

void Messenger::send(const std::string& message)
{
    if (message.size() > (std::size_t) maxMessageSize)
        throw Error("message is too large to frame");

    auto guard = Threads::ScopedLock {impl->mutex};

    if (!impl->channel || !impl->channel->isOpen())
        return;

    try
    {
        // Header and payload go out as two writes so framing never copies
        // the payload - the mutex keeps them adjacent on the stream.
        auto header = encodeHeader((int) message.size());
        impl->channel->send({header.data(), (std::size_t) headerSize});
        impl->channel->send(message);
    }
    catch (const Error&)
    {
        // The reader is about to hear the same news and report it.
    }
}

void Messenger::work()
{
    auto dialed = !impl->name.empty();

    if (dialed && !dial())
    {
        if (!impl->stop)
            notifyMain([this] { onDisconnected(); });

        impl->workerDone = true;
        return;
    }

    if (dialed)
        notifyMain([this] { onConnected(); });

    readUntilGone();
    impl->workerDone = true;
}

bool Messenger::dial()
{
    auto deadline = Time::Deadline {impl->timeout};

    while (!impl->stop)
    {
        try
        {
            auto opened = Channel::connect(impl->name, Time::MS {0});

            auto guard = Threads::ScopedLock {impl->mutex};
            impl->channel.emplace(std::move(opened));
            return true;
        }
        catch (const Error&)
        {
            if (deadline.expired())
                return false;
        }

        auto remaining = deadline.remaining();
        impl->waitBeforeRetrying(remaining < dialRetry ? remaining : dialRetry);
    }

    return false;
}

void Messenger::readUntilGone()
{
    try
    {
        for (;;)
        {
            auto message = receiveFrame(*impl->channel);

            // An interrupted read surfaces as end of stream; the flag is
            // what tells a teardown apart from the peer leaving.
            if (impl->stop)
                return;

            if (!message)
                break;

            notifyMain([this, delivered = std::move(*message)]() mutable
                       { onMessage(std::move(delivered)); });
        }
    }
    catch (const Error&)
    {
        // A broken stream ends the conversation the same way a clean
        // close does.
    }

    if (impl->stop)
        return;

    {
        auto guard = Threads::ScopedLock {impl->mutex};
        impl->channel.reset();
    }

    notifyMain([this] { onDisconnected(); });
}

void Messenger::notifyMain(Callback callback)
{
    Threads::callAsync(
        [sharedImpl = this->impl, onMain = std::move(callback)]
        {
            if (!sharedImpl->stop)
                onMain();
        });
}

// sessions is touched only on the main thread - the adoption closures run
// there, and so does the destructor - so it needs no lock.
struct MessageServer::Impl
{
    std::optional<ChannelServer> server;
    Vector<OwningPointer<Messenger>> sessions;
    Vector<OwningPointer<Messenger>> ending;

    std::atomic<bool> stop = false;
    Threads::Thread acceptor {{.name = "IPC Acceptor"}};

    // A session queues its onDisconnected before it reports finished, and
    // ~Messenger drops an undelivered one - so the reap waits behind it.
    void reapFinishedSessionsLater(const std::shared_ptr<Impl>& self)
    {
        sessions.eraseIf(
            [this](OwningPointer<Messenger>& candidate)
            {
                if (!candidate->finished())
                    return false;

                ending.add(std::move(candidate));
                return true;
            });

        if (!ending.empty())
            Threads::callAsync([self] { self->ending.clear(); });
    }
};

MessageServer::MessageServer(std::string_view name)
    : impl(std::make_shared<Impl>())
{
    impl->server.emplace(name);
    impl->acceptor.start([this] { acceptLoop(); });
}

MessageServer::~MessageServer()
{
    impl->stop = true;
    impl->server->interrupt();

    impl->acceptor.join();

    // The sessions die here, on the main thread, not whenever the last
    // queued delivery lets go of impl: each Messenger destructor is what
    // guarantees its callbacks never fire again.
    impl->sessions.clear();
    impl->ending.clear();
}

void MessageServer::acceptLoop()
{
    while (!impl->stop)
    {
        auto accepted = std::optional<Channel> {};

        try
        {
            accepted = impl->server->accept(acceptSlice);
        }
        catch (const Error&)
        {
            return;
        }

        if (!accepted)
            continue;

        // The session reads from birth, on this thread's say-so: adoption
        // must not wait for a main-thread tick, because the main thread
        // may itself be blocked in a send() this reader has to drain (a
        // same-process peer greeting us with more than a socket buffer).
        // The wiring closure is queued BEFORE reading begins, so anything
        // the session hears lands behind it - onClient always runs first.
        auto* session = new Messenger(std::move(*accepted));

        Threads::callAsync(
            [impl = this->impl, this, session]
            {
                auto owned = OwningPointer<Messenger> {session};

                if (impl->stop)
                    return; // owned reaps the never-delivered session

                impl->reapFinishedSessionsLater(impl);

                auto& stored = impl->sessions.add(std::move(owned));
                onClient(*stored);
            });

        session->begin();
    }
}

} // namespace eacp::IPC
