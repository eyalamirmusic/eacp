// UDP datagrams both ways, printed as they arrive with the time and the
// sender's address.
//
//   UdpDemo                                   two peers on loopback play ping-pong
//   UdpDemo --listen [--port PORT] [--any]    echo every datagram back (9876)
//   UdpDemo --send MSG [--host H] [--port P]  one datagram to a listener, one reply
//
// Two copies talk to each other: run --listen in one and --send in the other.
// Across machines, give both --any (the listener's firewall will ask) and aim
// --send at the listener's address with --host.

#include <Gallery/Demo.h>
#include <eacp/Core/App/Args.h>
#include <eacp/Network/Network.h>

#include <string>

namespace UdpDemoDemo
{
using namespace eacp;

namespace
{
constexpr auto defaultPort = std::uint16_t {9876};
constexpr auto replyTimeout = Time::MS {5000};
constexpr auto roundsToPlay = 3;

std::string described(const UDP::Address& address)
{
    return Strings::format("{}:{}", address.host, address.port);
}

void printDatagram(const Time::Stopwatch& clock,
                   const std::string& receiver,
                   const UDP::Datagram& datagram)
{
    Console::print(Strings::format("[{:8.2f} ms] {} heard \"{}\" from {}",
                                   clock.elapsedMilliseconds(),
                                   receiver,
                                   datagram.bytes,
                                   described(datagram.sender)));
}

UDP::Options optionsFor(bool anyInterface)
{
    return {.bindTo = anyInterface ? BindInterface::any : BindInterface::loopback};
}

UDP::Address loopbackOf(const UDP::AsyncSocket& socket)
{
    return {"127.0.0.1", socket.port()};
}

int playPingPong()
{
    auto clock = Time::Stopwatch();
    auto ping = UDP::AsyncSocket();
    auto pong = UDP::AsyncSocket();
    auto repliesHeard = 0;
    auto failed = false;

    Console::print(Strings::format(
        "ping on port {}, pong on port {}", ping.port(), pong.port()));

    auto sendRound = [&ping, &pong](int round)
    { ping.sendTo(loopbackOf(pong), Strings::format("ping {}", round)); };

    pong.onDatagram = [&clock, &pong](UDP::Datagram datagram)
    {
        printDatagram(clock, "pong", datagram);
        auto round = datagram.bytes.substr(datagram.bytes.find(' ') + 1);
        pong.sendTo(datagram.sender, "pong " + round);
    };

    ping.onDatagram = [&clock, &repliesHeard, &sendRound](UDP::Datagram datagram)
    {
        printDatagram(clock, "ping", datagram);

        if (++repliesHeard < roundsToPlay)
            sendRound(repliesHeard + 1);
    };

    auto fail = [&failed](const std::string& error)
    {
        Console::printError("UdpDemo: " + error);
        failed = true;
    };

    ping.onError = fail;
    pong.onError = fail;

    sendRound(1);

    auto over = [&repliesHeard, &failed]
    { return failed || repliesHeard == roundsToPlay; };

    if (!Threads::runEventLoopUntil(over, replyTimeout))
    {
        Console::printError("UdpDemo: timed out waiting for the replies");
        return 1;
    }

    return failed ? 1 : 0;
}

int runEchoListener(std::uint16_t port, bool anyInterface)
{
    auto clock = Time::Stopwatch();
    auto socket = UDP::AsyncSocket(port, optionsFor(anyInterface));
    auto failed = false;

    socket.onDatagram = [&clock, &socket](UDP::Datagram datagram)
    {
        printDatagram(clock, "listener", datagram);
        socket.sendTo(datagram.sender, "echo: " + datagram.bytes);
    };

    socket.onError = [&failed](const std::string& error)
    {
        Console::printError("UdpDemo: " + error);
        failed = true;
        Threads::stopEventLoop();
    };

    Console::print(
        Strings::format("listening for datagrams on {} port {} (ctrl-c to stop)",
                        anyInterface ? "every interface," : "loopback,",
                        socket.port()));

    Threads::runEventLoop();
    return failed ? 1 : 0;
}

int sendOne(const UDP::Address& destination,
            const std::string& message,
            bool anyInterface)
{
    auto clock = Time::Stopwatch();
    auto options = optionsFor(anyInterface);
    options.receiveTimeout = replyTimeout;

    auto socket = UDP::Socket::bind(0, options);
    socket.connect(destination);

    Console::print(Strings::format("port {} sending \"{}\" to {}",
                                   socket.port(),
                                   message,
                                   described(destination)));
    socket.send(message);

    try
    {
        printDatagram(clock, "sender", socket.receive());
        return 0;
    }
    catch (const UDP::TimeoutError&)
    {
        Console::printError(Strings::format(
            "UdpDemo: no reply from {} - is UdpDemo --listen running?",
            described(destination)));
        return 1;
    }
}
} // namespace
} // namespace UdpDemoDemo

EACP_DEMO(UdpDemo)
{
    auto listen = false;
    auto anyInterface = false;
    auto message = std::optional<std::string> {};
    auto host = std::string {"127.0.0.1"};
    auto port = defaultPort;

    auto cli = Args::Parser {
        "UdpDemo",
        "UDP datagrams both ways: with no options, two sockets in one process play "
        "ping-pong over loopback."};

    cli.flag("--listen", listen, "echo every datagram back to its sender");
    cli.option("--send", message, "send one datagram and print the reply")
        .hint("<message>");
    cli.option("--host", host, "where --send sends").hint("<host>");
    cli.option("--port", port, "the port --listen binds, or --send sends to")
        .atLeast(1)
        .atMost(65535);
    cli.flag(
        "--any", anyInterface, "bind every interface, to talk to other machines");
    cli.epilogue("Two copies talk to each other:\n"
                 "  UdpDemo --listen\n"
                 "  UdpDemo --send hello");

    if (auto code = cli.exitCodeFor(cli.parse(argc, argv)))
        return *code;

    if (listen && message)
        return cli.fail("--listen and --send cannot be combined");

    try
    {
        if (listen)
            return runEchoListener(port, anyInterface);

        if (message)
            return sendOne({host, port}, *message, anyInterface);

        return playPingPong();
    }
    catch (const UDP::Error& e)
    {
        Console::printError(Strings::format("UdpDemo: {}", e.what()));
        return 1;
    }
}
