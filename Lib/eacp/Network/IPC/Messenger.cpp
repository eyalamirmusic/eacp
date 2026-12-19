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
constexpr auto dialRetry = Time::MS {25};
constexpr auto acceptSlice = Time::MS {200};
constexpr auto interruptRetry = Time::MS {5};

// Little-endian 32-bit payload length.
constexpr auto headerSize = 4;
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

// False when the stream ended first; result keeps what arrived.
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

// nullopt when the stream ended between frames; throws when it ended inside one.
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
        auto header = encodeHeader((int) message.size());
        impl->channel->send({header.data(), (std::size_t) headerSize});
        impl->channel->send(message);
    }
    catch (const Error&)
    {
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

struct MessageServer::Impl
{
    std::optional<ChannelServer> server;
    Vector<OwningPointer<Messenger>> sessions;
    Vector<OwningPointer<Messenger>> ending;

    std::atomic<bool> stop = false;
    Threads::Thread acceptor {{.name = "IPC Acceptor"}};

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

        auto* session = new Messenger(std::move(*accepted));

        Threads::callAsync(
            [impl = this->impl, this, session]
            {
                auto owned = OwningPointer<Messenger> {session};

                if (impl->stop)
                    return;

                impl->reapFinishedSessionsLater(impl);

                auto& stored = impl->sessions.add(std::move(owned));
                onClient(*stored);
            });

        session->begin();
    }
}

} // namespace eacp::IPC
