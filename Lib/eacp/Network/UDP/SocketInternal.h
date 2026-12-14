#pragma once

#include "Socket.h"

// The platform-specific socket backend, kept behind this header so Socket.cpp
// stays platform-free: Socket-Posix.cpp (macOS, iOS, Linux, Android) and
// Socket-Windows.cpp (Winsock). Each also defines resolve() and
// ResolvedAddress::toAddress(), which need the platform's resolver.
namespace eacp::UDP::detail
{

// An int fd on POSIX, a SOCKET on Windows, both -1 when invalid once narrowed
// to intptr_t - the same handle TCP's backend uses.
using NativeSocket = std::intptr_t;
inline constexpr NativeSocket invalidSocket = -1;

// Opens and binds a datagram socket on port (0 picks an ephemeral one),
// writing the actually-bound address and port back to boundAddress. Throws
// UDP::Error.
NativeSocket
    socketBind(std::uint16_t port, const Options& options, Address& boundAddress);

// Closes the handle. A no-op on invalidSocket.
void socketClose(NativeSocket socket) noexcept;

void socketConnect(NativeSocket socket, Family family, const Address& peer);

void socketSendTo(NativeSocket socket,
                  Family family,
                  const Address& destination,
                  std::string_view bytes);

void socketSendTo(NativeSocket socket,
                  Family family,
                  const ResolvedAddress& destination,
                  std::string_view bytes);

void socketSend(NativeSocket socket, std::string_view bytes);

// Waits up to timeout (forever when zero or negative) for a datagram or for
// wakeOn to become readable, then reads one datagram into buffer, returning
// its size and writing who sent it to sender. Throws TimeoutError when the
// timeout elapses and Error once wakeOn is readable.
int socketReceive(NativeSocket socket,
                  NativeSocket wakeOn,
                  Time::MS timeout,
                  char* buffer,
                  int length,
                  Address& sender);

// Reads one datagram into buffer if one is already queued, without waiting;
// nullopt when none is. Throws Error only when the socket fails.
std::optional<ReceivedDatagram>
    socketTryReceive(NativeSocket socket, char* buffer, std::size_t length);

} // namespace eacp::UDP::detail
