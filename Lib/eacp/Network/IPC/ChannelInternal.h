#pragma once

#include "Channel.h"

#include <eacp/Core/Utils/FilePath.h>

// Every safeName below is already folded by foldToFileName().
namespace eacp::IPC::detail
{

// An fd on POSIX, a HANDLE on Windows.
using NativeChannel = std::intptr_t;
inline constexpr NativeChannel invalidChannel = -1;

// POSIX only: the per-user directory the sockets live in.
FilePath channelRoot();

// invalidChannel when nobody serves the name yet.
NativeChannel channelTryConnect(const std::string& safeName);

// The caller must hold the server lock for the name.
NativeChannel channelBind(const std::string& safeName);

// Stays signalled once signalled. A pipe on POSIX; one manual-reset event on
// Windows, held in both fields.
struct ChannelWaker
{
    std::intptr_t waitOn = -1;
    std::intptr_t signalWith = -1;
};

ChannelWaker channelWakerCreate();
void channelWakerSignal(const ChannelWaker& waker) noexcept;
void channelWakerClose(ChannelWaker& waker) noexcept;

// invalidChannel on timeout or a signalled waker; zero or less waits forever.
// Windows replaces listener on every accept.
NativeChannel channelAccept(NativeChannel& listener,
                            const std::string& safeName,
                            const ChannelWaker& waker,
                            Time::MS timeout);

int channelSend(NativeChannel channel, const char* data, int length);

// Zero when the peer closed the stream.
int channelReceive(NativeChannel channel, char* buffer, int length);

// Wakes blocked I/O as end of stream. Permanent on POSIX; on Windows only I/O
// already in flight, so repeat until the reader exits.
void channelCancel(NativeChannel channel) noexcept;

void channelClose(NativeChannel channel) noexcept;

// The caller must still hold the server lock.
void channelServerClose(NativeChannel listener,
                        const std::string& safeName) noexcept;

} // namespace eacp::IPC::detail
