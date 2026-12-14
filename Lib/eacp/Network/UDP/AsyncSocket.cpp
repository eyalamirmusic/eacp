#include "AsyncSocket.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/Thread.h>

#include <atomic>

namespace eacp::UDP
{

// Shared with every delivery queued onto the main thread: a delivery that
// runs after the AsyncSocket died still finds the stop flag, and backs off,
// instead of dangling.
struct AsyncSocket::Impl
{
    explicit Impl(Socket bound)
        : socket(std::move(bound))
    {
        socket.setReceiveTimeout({});
    }

    Socket socket;
    std::atomic<bool> stop = false;
    std::atomic<bool> receiving = true;
    Threads::Thread reader {{.name = "UDP Receiver"}};
};

AsyncSocket::AsyncSocket(std::uint16_t port, Options options)
    : AsyncSocket(Socket::bind(port, options))
{
}

AsyncSocket::AsyncSocket(Socket bound)
    : impl(std::make_shared<Impl>(std::move(bound)))
{
    impl->reader.start([this] { readUntilStopped(); });
}

AsyncSocket::~AsyncSocket()
{
    impl->stop = true;
    impl->socket.interrupt();
    impl->reader.join();
}

std::uint16_t AsyncSocket::port() const
{
    return impl->socket.port();
}

bool AsyncSocket::isReceiving() const
{
    return impl->receiving;
}

void AsyncSocket::connect(const Address& peer)
{
    impl->socket.connect(peer);
}

void AsyncSocket::sendTo(const Address& destination, std::string_view bytes)
{
    impl->socket.sendTo(destination, bytes);
}

void AsyncSocket::sendTo(const ResolvedAddress& destination, std::string_view bytes)
{
    impl->socket.sendTo(destination, bytes);
}

void AsyncSocket::send(std::string_view bytes)
{
    impl->socket.send(bytes);
}

void AsyncSocket::readUntilStopped()
{
    try
    {
        for (;;)
        {
            auto datagram = impl->socket.receive();

            if (impl->stop)
                return;

            notifyMain([this, arrived = std::move(datagram)]() mutable
                       { onDatagram(std::move(arrived)); });
        }
    }
    catch (const Error& error)
    {
        impl->receiving = false;

        if (!impl->stop)
            notifyMain([this, message = std::string {error.what()}]
                       { onError(message); });
    }
}

void AsyncSocket::notifyMain(Callback callback)
{
    Threads::callAsync(
        [sharedImpl = impl, onMain = std::move(callback)]
        {
            if (!sharedImpl->stop)
                onMain();
        });
}

} // namespace eacp::UDP
