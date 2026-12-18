#pragma once

#include "Socket.h"

namespace eacp::UDP::detail
{

// An int fd on POSIX, a SOCKET on Windows.
using NativeSocket = std::intptr_t;
inline constexpr NativeSocket invalidSocket = -1;

// Port 0 picks an ephemeral port; the bound one is written to boundAddress.
NativeSocket
    socketBind(std::uint16_t port, const Options& options, Address& boundAddress);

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

// A zero or negative timeout waits forever. Throws Error once wakeOn is
// readable.
int socketReceive(NativeSocket socket,
                  NativeSocket wakeOn,
                  Time::MS timeout,
                  char* buffer,
                  int length,
                  Address& sender);

// Never waits.
std::optional<ReceivedDatagram>
    socketTryReceive(NativeSocket socket, char* buffer, std::size_t length);

} // namespace eacp::UDP::detail
