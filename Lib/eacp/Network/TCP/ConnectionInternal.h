#pragma once

#include "Connection.h"

namespace eacp::TCP::detail
{

// An int fd on POSIX, a SOCKET on Windows.
using NativeSocket = std::intptr_t;
inline constexpr NativeSocket invalidSocket = -1;

NativeSocket socketConnect(const Address& address,
                           Time::MS connectTimeout,
                           Time::MS ioTimeout);

void socketClose(NativeSocket socket) noexcept;

// Zero or negative blocks forever.
void socketSetIoTimeout(NativeSocket socket, Time::MS ioTimeout);

void socketSendSmallWritesWithoutDelay(NativeSocket socket);

// One write; always returns > 0 or throws.
int socketSend(NativeSocket socket, const char* data, int length);

// One read; 0 when the peer closed cleanly.
int socketReceive(NativeSocket socket, char* buffer, int length);

// Port 0 picks an ephemeral port, written to boundPort.
NativeSocket
    socketListen(std::uint16_t port, std::uint16_t& boundPort, BindInterface bindTo);

// Ends a blocked and every later send or receive; the handle stays open.
void socketShutdown(NativeSocket socket) noexcept;

// Stays signalled, so a signal sent before socketAccept waits is not lost.
struct AcceptWaker
{
    NativeSocket waitOn = invalidSocket;
    NativeSocket signalWith = invalidSocket;
};

AcceptWaker acceptWakerCreate();
void acceptWakerSignal(const AcceptWaker& waker) noexcept;
void acceptWakerClose(AcceptWaker& waker) noexcept;

// Throws TCP::Error on timeout, failure, or once waker is signalled.
NativeSocket socketAccept(NativeSocket listenSocket,
                          const AcceptWaker& waker,
                          Time::MS acceptTimeout,
                          Time::MS ioTimeout,
                          Address& peer);

} // namespace eacp::TCP::detail
