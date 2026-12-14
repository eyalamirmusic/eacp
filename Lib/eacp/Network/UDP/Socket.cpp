#include "SocketInternal.h"

#include "../TCP/ConnectionInternal.h"

namespace eacp::UDP
{
namespace
{
// Room for the largest datagram either family can carry, so a read never
// truncates one.
constexpr auto receiveBufferSize = 65536;

// TCP's accept waker is exactly what a blocked receive needs too: a handle
// select or poll can wait on beside the socket, which stays readable once
// signalled so a wake that lands before the wait is not lost.
TCP::detail::AcceptWaker createWaker()
{
    try
    {
        return TCP::detail::acceptWakerCreate();
    }
    catch (const TCP::Error& error)
    {
        throw Error(error.what());
    }
}
} // namespace

// The socket lives in Impl so its destructor is the single place it gets torn
// down: ~Socket, move-assignment and close() all funnel here.
struct Socket::Impl
{
    ~Impl()
    {
        detail::socketClose(socket);
        TCP::detail::acceptWakerClose(waker);
    }

    detail::NativeSocket socket = detail::invalidSocket;
    TCP::detail::AcceptWaker waker;
    Options options;
    Address local;
    bool connected = false;
    std::string buffer;
};

Socket::Socket() = default;
Socket::~Socket() = default;
Socket::Socket(Socket&&) noexcept = default;
Socket& Socket::operator=(Socket&&) noexcept = default;

Socket Socket::bind(std::uint16_t port, Options options)
{
    auto local = Address {"", port};
    auto socket = detail::socketBind(port, options, local);

    auto bound = Socket {};
    bound.impl.create();
    bound.impl->socket = socket;
    bound.impl->options = std::move(options);
    bound.impl->local = std::move(local);
    bound.impl->waker = createWaker();
    return bound;
}

bool Socket::isOpen() const
{
    return impl && impl->socket != detail::invalidSocket;
}

void Socket::close()
{
    if (!isOpen())
        return;

    detail::socketClose(impl->socket);
    impl->socket = detail::invalidSocket;
}

std::uint16_t Socket::port() const
{
    return impl ? impl->local.port : 0;
}

Address Socket::localAddress() const
{
    return impl ? impl->local : Address {"", 0};
}

Family Socket::family() const
{
    return impl ? impl->options.family : Family::ipv4;
}

void Socket::connect(const Address& peer)
{
    if (!isOpen())
        throw Error("connect() on a closed UDP socket");

    detail::socketConnect(impl->socket, impl->options.family, peer);
    impl->connected = true;
}

void Socket::sendTo(const Address& destination, std::string_view bytes)
{
    if (!isOpen())
        throw Error("sendTo() on a closed UDP socket");

    detail::socketSendTo(impl->socket, impl->options.family, destination, bytes);
}

void Socket::sendTo(const ResolvedAddress& destination, std::string_view bytes)
{
    if (!isOpen())
        throw Error("sendTo() on a closed UDP socket");

    detail::socketSendTo(impl->socket, impl->options.family, destination, bytes);
}

void Socket::send(std::string_view bytes)
{
    if (!isOpen())
        throw Error("send() on a closed UDP socket");

    if (!impl->connected)
        throw Error("send() on a UDP socket with no peer; connect() first");

    detail::socketSend(impl->socket, bytes);
}

Datagram Socket::receive()
{
    if (!isOpen())
        throw Error("receive() on a closed UDP socket");

    impl->buffer.resize((std::size_t) receiveBufferSize);

    auto datagram = Datagram {};
    auto size = detail::socketReceive(impl->socket,
                                      impl->waker.waitOn,
                                      impl->options.receiveTimeout,
                                      impl->buffer.data(),
                                      receiveBufferSize,
                                      datagram.sender);

    datagram.bytes.assign(impl->buffer.data(), (std::size_t) size);
    return datagram;
}

std::optional<Datagram> Socket::tryReceive()
{
    if (!isOpen())
        throw Error("tryReceive() on a closed UDP socket");

    impl->buffer.resize((std::size_t) receiveBufferSize);

    auto received = detail::socketTryReceive(
        impl->socket, impl->buffer.data(), impl->buffer.size());

    if (!received)
        return std::nullopt;

    auto datagram = Datagram {};
    datagram.bytes.assign(impl->buffer.data(), received->size);
    datagram.sender = received->sender.toAddress();
    return datagram;
}

std::optional<ReceivedDatagram> Socket::tryReceive(Span<char> buffer)
{
    if (!isOpen())
        throw Error("tryReceive() on a closed UDP socket");

    return detail::socketTryReceive(impl->socket, buffer.data(), buffer.getSize());
}

void Socket::setReceiveTimeout(Time::MS timeout)
{
    if (impl)
        impl->options.receiveTimeout = timeout;
}

void Socket::interrupt()
{
    if (impl)
        TCP::detail::acceptWakerSignal(impl->waker);
}

} // namespace eacp::UDP
