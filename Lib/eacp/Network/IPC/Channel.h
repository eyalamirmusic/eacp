#pragma once

#include "Lock.h"

#include <optional>

namespace eacp::IPC
{

// One thread may send while another receives; no more. A peer that exits
// ends the stream: receive() returns empty and send() throws.
class Channel
{
public:
    // Retries until timeout while nobody serves name; zero or less tries once.
    // Throws IPC::Error when nobody answered.
    static Channel connect(std::string_view name,
                           Time::MS timeout = Time::MS {5000});

    ~Channel();

    Channel(Channel&&) noexcept;
    Channel& operator=(Channel&&) noexcept;

    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;

    [[nodiscard]] bool isOpen() const;
    void close();

    // Any thread; close() is not, so tear down as interrupt, join, close. On
    // Windows it wakes only I/O already in flight: repeat until the reader exits.
    void interrupt();

    void send(std::string_view bytes);

    // Throws if the peer closes before the delimiter arrives.
    std::string receiveUntil(char delimiter);

    std::string receiveLine();

    // Empty when the peer closed the stream.
    std::string receive(int maxBytes = 4096);

    // Zero when the peer closed the stream.
    int receive(char* buffer, int maxBytes);

private:
    friend class ChannelServer;

    Channel();

    struct Impl;
    OwningPointer<Impl> impl;
};

class ChannelServer
{
public:
    // Throws IPC::Error when another live server holds name. Keep names short:
    // on POSIX they become a socket path with a hard length limit.
    explicit ChannelServer(std::string_view name);

    ~ChannelServer();

    ChannelServer(ChannelServer&&) noexcept;
    ChannelServer& operator=(ChannelServer&&) noexcept;

    ChannelServer(const ChannelServer&) = delete;
    ChannelServer& operator=(const ChannelServer&) = delete;

    [[nodiscard]] bool isListening() const;

    void close();

    // Waits forever by default; a positive timeout returns nullopt when it
    // elapses.
    std::optional<Channel> accept(Time::MS timeout = {});

    // Any thread. This and every later accept() return nullopt.
    void interrupt();

private:
    struct Impl;
    OwningPointer<Impl> impl;
};

} // namespace eacp::IPC
