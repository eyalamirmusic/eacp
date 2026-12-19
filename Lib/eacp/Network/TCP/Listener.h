#pragma once

#include "Connection.h"

namespace eacp::TCP
{

// Move-only; listening until destroyed.
class Listener
{
public:
    // Port 0 picks an ephemeral port; read it from port(). timeouts.connect
    // bounds accept(), timeouts.io passes to each accepted Connection.
    static Listener bind(std::uint16_t port,
                         Timeouts timeouts = {},
                         BindInterface bindTo = BindInterface::loopback);

    ~Listener();

    Listener(Listener&&) noexcept;
    Listener& operator=(Listener&&) noexcept;

    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

    [[nodiscard]] bool isListening() const;
    void close();

    [[nodiscard]] std::uint16_t port() const;

    Connection accept();

    // Makes a blocked and every later accept() throw. Any thread.
    void interrupt();

private:
    Listener();

    struct Impl;
    OwningPointer<Impl> impl;
};

} // namespace eacp::TCP
