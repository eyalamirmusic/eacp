#include "Common.h"

#include <eacp/Core/Threads/ThreadUtils.h>

using namespace nano;

namespace UdpSocketTests
{
using eacp::Vector;
using eacp::Threads::runEventLoopUntil;
using eacp::UDP::Address;
using eacp::UDP::AsyncSocket;
using eacp::UDP::Datagram;
using eacp::UDP::Error;
using eacp::UDP::Family;
using eacp::UDP::Options;
using eacp::UDP::ReceivedDatagram;
using eacp::UDP::ResolvedAddress;
using eacp::UDP::Socket;
using eacp::UDP::TimeoutError;

namespace
{
// A lost datagram on loopback is a bug, not weather, so a receive that waits
// this long has failed rather than been unlucky.
constexpr auto receiveBound = eacp::Time::MS {5000};

Options boundedOptions()
{
    return {.receiveTimeout = receiveBound};
}

Socket bindBounded()
{
    return Socket::bind(0, boundedOptions());
}

Address loopback(const Socket& socket)
{
    return {"127.0.0.1", socket.port()};
}

Address loopback(const AsyncSocket& socket)
{
    return {"127.0.0.1", socket.port()};
}

template <typename Body>
bool throwsError(Body&& body)
{
    try
    {
        body();
    }
    catch (const Error&)
    {
        return true;
    }

    return false;
}

Vector<std::string> sorted(Vector<std::string> texts)
{
    texts.sort();
    return texts;
}

// An interrupt has to beat the blocked call's own timeout by a margin a
// stalled CI runner cannot close, so a late wake still reads as a wake and
// only a missing one runs into the timeout.
constexpr auto blockedReceiveTimeout = eacp::Time::MS {15000};
constexpr auto wakeWindow = eacp::Time::MS {5000};

void waitUntilAboutToBlock(const std::atomic<bool>& started)
{
    while (!started.load())
        eacp::Time::sleepMS(1);

    eacp::Time::sleepMS(20);
}

constexpr auto asyncPumpTimeout = eacp::Time::MS {10000};

// Loopback has queued a datagram by the time sendTo returns everywhere we have
// looked, but nothing promises it, so a poll for one is bounded instead.
std::optional<Datagram> pollUntilQueued(Socket& socket)
{
    auto deadline = eacp::Time::Deadline {receiveBound};

    while (!deadline.expired())
    {
        if (auto datagram = socket.tryReceive())
            return datagram;

        eacp::Time::sleepMS(1);
    }

    return std::nullopt;
}

std::optional<ReceivedDatagram> pollIntoUntilQueued(Socket& socket,
                                                    eacp::Span<char> buffer)
{
    auto deadline = eacp::Time::Deadline {receiveBound};

    while (!deadline.expired())
    {
        if (auto received = socket.tryReceive(buffer))
            return received;

        eacp::Time::sleepMS(1);
    }

    return std::nullopt;
}

// A datagram sent before a port was bound can still be in flight when it is,
// and land there: macOS hands loopback packets to an input thread, so sendTo
// returns before delivery. Those earlier ones are skipped, not failed on.
bool receivesEventually(Socket& socket, const std::string& expected)
{
    try
    {
        while (socket.receive().bytes != expected)
        {
        }
    }
    catch (const TimeoutError&)
    {
        return false;
    }

    return true;
}
} // namespace

auto tUdpEphemeralPort = test("Udp/bindZeroAssignsAnEphemeralPort") = []
{
    auto socket = Socket::bind();
    check(socket.isOpen());
    check(socket.port() != 0);
    check(socket.family() == Family::ipv4);
};

auto tUdpTwoEphemeralPorts = test("Udp/twoSocketsGetDifferentPorts") = []
{
    auto first = Socket::bind();
    auto second = Socket::bind();
    check(first.port() != second.port());
};

auto tUdpRoundTrip = test("Udp/roundTripsADatagramOverLoopback") = []
{
    auto receiver = bindBounded();
    auto sender = bindBounded();

    sender.sendTo(loopback(receiver), "hello");
    auto datagram = receiver.receive();

    check(datagram.bytes == "hello");
};

auto tUdpSenderAddress = test("Udp/receiveReportsTheSender") = []
{
    auto receiver = bindBounded();
    auto sender = bindBounded();

    sender.sendTo(loopback(receiver), "who am i");
    auto datagram = receiver.receive();

    check(datagram.sender.host == "127.0.0.1");
    check(datagram.sender.port == sender.port());
    check(datagram.sender == loopback(sender));
};

auto tUdpReplyToSender = test("Udp/aReplyToTheReportedSenderReachesIt") = []
{
    auto server = bindBounded();
    auto client = bindBounded();

    auto echo = eacp::Threads::Thread(
        [&]
        {
            auto request = server.receive();
            server.sendTo(request.sender, "echo: " + request.bytes);
        });

    client.sendTo(loopback(server), "ping");
    auto reply = client.receive();
    echo.join();

    check(reply.bytes == "echo: ping");
    check(reply.sender == loopback(server));
};

auto tUdpBoundaries = test("Udp/eachDatagramArrivesWholeAndSeparate") = []
{
    constexpr auto count = 50;
    auto receiver = bindBounded();
    auto sender = bindBounded();

    auto sent = Vector<std::string> {};

    for (auto i = 0; i < count; ++i)
    {
        sent.add(eacp::Strings::format("datagram-{}", i));
        sender.sendTo(loopback(receiver), sent.back());
    }

    auto received = Vector<std::string> {};

    for (auto i = 0; i < count; ++i)
        received.add(receiver.receive().bytes);

    check(sorted(received) == sorted(sent));
};

auto tUdpMaximumPayload = test("Udp/carriesADatagramOfTheMaximumSize") = []
{
    auto payload = pattern(7, eacp::UDP::maxDatagramSize);
    auto receiver = bindBounded();
    auto sender = bindBounded();

    sender.sendTo(loopback(receiver), payload);
    auto datagram = receiver.receive();

    check(datagram.bytes.size() == payload.size());
    check(datagram.bytes == payload);
};

auto tUdpOversized = test("Udp/aDatagramTooLargeToSendThrows") = []
{
    auto receiver = bindBounded();
    auto sender = bindBounded();
    auto tooBig = std::string(eacp::UDP::maxDatagramSize + 1, 'x');

    check(throwsError([&] { sender.sendTo(loopback(receiver), tooBig); }));
};

auto tUdpEmptyDatagram = test("Udp/anEmptyDatagramArrivesEmpty") = []
{
    auto receiver = bindBounded();
    auto sender = bindBounded();

    sender.sendTo(loopback(receiver), {});
    sender.sendTo(loopback(receiver), "after");

    auto first = receiver.receive();
    auto second = receiver.receive();

    check(first.bytes.empty());
    check(first.sender == loopback(sender));
    check(second.bytes == "after");
};

auto tUdpBinary = test("Udp/binaryPayloadWithNulsRoundTrips") = []
{
    auto payload = std::string {};

    for (auto b = 0; b < 256; ++b)
        payload.push_back((char) b);

    auto receiver = bindBounded();
    auto sender = bindBounded();

    sender.sendTo(loopback(receiver), payload);
    check(receiver.receive().bytes == payload);
};

auto tUdpTimeout = test("Udp/receiveTimesOutWithTimeoutErrorWhenNothingArrives") = []
{
    auto receiver = Socket::bind(0, {.receiveTimeout = eacp::Time::MS {30}});

    auto timedOut = false;

    try
    {
        receiver.receive();
    }
    catch (const TimeoutError&)
    {
        timedOut = true;
    }

    check(timedOut);
};

auto tUdpSetTimeout = test("Udp/setReceiveTimeoutBoundsALaterReceive") = []
{
    auto receiver = Socket::bind();
    receiver.setReceiveTimeout(eacp::Time::MS {30});

    auto timedOut = false;

    try
    {
        receiver.receive();
    }
    catch (const TimeoutError&)
    {
        timedOut = true;
    }

    check(timedOut);
};

auto tUdpInterrupt = test("Udp/interruptWakesABlockedReceive") = []
{
    auto receiver = Socket::bind(0, {.receiveTimeout = blockedReceiveTimeout});

    auto started = std::atomic<bool> {false};
    auto interrupted = std::atomic<bool> {false};
    auto timedOut = std::atomic<bool> {false};

    auto receiveOnce = [&]
    {
        try
        {
            started = true;
            receiver.receive();
        }
        catch (const TimeoutError&)
        {
            timedOut = true;
        }
        catch (const Error&)
        {
            interrupted = true;
        }
    };

    auto reader = eacp::Threads::Thread(receiveOnce);

    waitUntilAboutToBlock(started);
    auto promptly = eacp::Time::Deadline {wakeWindow};
    receiver.interrupt();
    reader.join();

    check(!promptly.expired());
    check(interrupted.load());
    check(!timedOut.load());

    auto laterOneThrows = false;

    try
    {
        receiver.receive();
    }
    catch (const TimeoutError&)
    {
    }
    catch (const Error&)
    {
        laterOneThrows = true;
    }

    check(laterOneThrows);
    check(!promptly.expired());
};

auto tUdpSendAfterInterrupt = test("Udp/sendingStillWorksAfterAnInterrupt") = []
{
    auto receiver = bindBounded();
    auto sender = bindBounded();

    sender.interrupt();
    sender.sendTo(loopback(receiver), "still here");

    check(receiver.receive().bytes == "still here");
};

auto tUdpConnect = test("Udp/connectSetsTheDefaultPeerAndFiltersOthers") = []
{
    auto receiver = bindBounded();
    auto peer = bindBounded();
    auto stranger = bindBounded();

    receiver.connect(loopback(peer));
    peer.connect(loopback(receiver));

    stranger.sendTo(loopback(receiver), "from a stranger");
    peer.send("from the peer");

    auto datagram = receiver.receive();
    check(datagram.bytes == "from the peer");
    check(datagram.sender == loopback(peer));

    receiver.send("back to the peer");
    check(peer.receive().bytes == "back to the peer");
};

auto tUdpSendWithoutPeer = test("Udp/sendWithoutConnectThrows") = []
{
    auto socket = Socket::bind();
    check(throwsError([&] { socket.send("nowhere"); }));
};

auto tUdpUnresolvable = test("Udp/sendToAnUnresolvableHostThrows") = []
{
    auto socket = Socket::bind();
    check(throwsError([&] { socket.sendTo({"eacp-udp-test.invalid", 9}, "x"); }));
};

auto tUdpPortTaken = test("Udp/bindingAPortAlreadyBoundThrows") = []
{
    auto first = Socket::bind();
    check(throwsError([&] { Socket::bind(first.port()); }));
};

auto tUdpRebindAfterClose = test("Udp/aClosedSocketsPortCanBeBoundAgain") = []
{
    auto port = std::uint16_t {0};

    {
        auto first = Socket::bind();
        port = first.port();
    }

    auto second = Socket::bind(port);
    check(second.port() == port);
};

// A datagram to a port nobody holds draws a port-unreachable answer, which
// Winsock reports on the next receive unless told not to. The socket must
// keep hearing everyone else.
auto tUdpDeadPeer = test("Udp/sendingToAClosedPortDoesNotBreakReceiving") = []
{
    auto deadPort = std::uint16_t {0};

    {
        auto gone = Socket::bind();
        deadPort = gone.port();
    }

    auto socket = bindBounded();
    auto friendly = bindBounded();

    socket.sendTo({"127.0.0.1", deadPort}, "anyone?");
    eacp::Time::sleepMS(50);
    socket.sendTo({"127.0.0.1", deadPort}, "anyone at all?");
    friendly.sendTo(loopback(socket), "i am");

    check(socket.receive().bytes == "i am");
};

auto tUdpConnectedDeadPeer = test("Udp/aConnectedSocketSurvivesItsPeerLeaving") = []
{
    auto socket = bindBounded();
    auto port = std::uint16_t {0};

    {
        auto gone = bindBounded();
        port = gone.port();
        socket.connect(loopback(gone));
    }

    socket.send("anyone?");
    eacp::Time::sleepMS(50);
    socket.send("still sending");

    auto later = Socket::bind(port, boundedOptions());
    socket.send("you came back");
    check(receivesEventually(later, "you came back"));
};

auto tUdpClose = test("Udp/closeMakesTheSocketNotOpenAndCallsThrow") = []
{
    auto socket = Socket::bind();
    socket.close();
    socket.close();

    check(!socket.isOpen());
    check(throwsError([&] { socket.receive(); }));
    check(throwsError([&] { socket.sendTo({"127.0.0.1", 9}, "x"); }));
};

auto tUdpMove = test("Udp/movingASocketKeepsItBound") = []
{
    auto original = bindBounded();
    auto port = original.port();
    auto socket = std::move(original);

    check(!original.isOpen()); // NOLINT - moved-from
    check(socket.isOpen());
    check(socket.port() == port);

    auto sender = bindBounded();
    sender.sendTo(loopback(socket), "moved");
    check(socket.receive().bytes == "moved");
};

auto tUdpBroadcast = test("Udp/aBroadcastSocketStillSendsToOnePeer") = []
{
    auto receiver = bindBounded();
    auto options = boundedOptions();
    options.broadcast = true;
    auto sender = Socket::bind(0, options);

    sender.sendTo(loopback(receiver), "unicast");
    check(receiver.receive().bytes == "unicast");
};

auto tUdpIpv6 = test("Udp/roundTripsOverIpv6Loopback") = []
{
    auto options = boundedOptions();
    options.family = Family::ipv6;

    auto receiver = std::optional<Socket> {};

    // A host with IPv6 switched off (some CI containers) has nothing to test.
    try
    {
        receiver.emplace(Socket::bind(0, options));
    }
    catch (const Error& error)
    {
        eacp::LOG("Udp: no IPv6 loopback here, skipping: ", error.what());
        return;
    }

    auto sender = Socket::bind(0, options);
    check(sender.family() == Family::ipv6);

    sender.sendTo({"::1", receiver->port()}, "over six");
    auto datagram = receiver->receive();

    check(datagram.bytes == "over six");
    check(datagram.sender.host == "::1");
    check(datagram.sender.port == sender.port());
};

auto tUdpTryReceiveEmpty =
    test("Udp/tryReceiveReturnsNothingAtOnceWhenNoDatagramIsQueued") = []
{
    // A long receive timeout, which tryReceive must not wait out.
    auto socket = Socket::bind(0, {.receiveTimeout = blockedReceiveTimeout});
    auto buffer = std::array<char, 64> {};
    auto promptly = eacp::Time::Deadline {wakeWindow};

    for (auto i = 0; i < 100; ++i)
    {
        check(!socket.tryReceive().has_value());
        check(!socket.tryReceive(buffer).has_value());
    }

    check(!promptly.expired());
};

auto tUdpTryReceiveQueued =
    test("Udp/tryReceiveReadsAQueuedDatagramAndItsSender") = []
{
    auto receiver = bindBounded();
    auto sender = bindBounded();

    sender.sendTo(loopback(receiver), "polled");
    auto datagram = pollUntilQueued(receiver);

    check(datagram.has_value());

    if (!datagram)
        return;

    check(datagram->bytes == "polled");
    check(datagram->sender == loopback(sender));
    check(!receiver.tryReceive().has_value());
};

auto tUdpTryReceiveDrains = test("Udp/tryReceiveDrainsEveryQueuedDatagram") = []
{
    constexpr auto count = 5;
    auto receiver = bindBounded();
    auto sender = bindBounded();
    auto sent = Vector<std::string> {};

    for (auto i = 0; i < count; ++i)
    {
        sent.add(eacp::Strings::format("queued-{}", i));
        sender.sendTo(loopback(receiver), sent.back());
    }

    auto received = Vector<std::string> {};

    for (auto i = 0; i < count; ++i)
        if (auto datagram = pollUntilQueued(receiver))
            received.add(datagram->bytes);

    check(sorted(received) == sorted(sent));
    check(!receiver.tryReceive().has_value());
};

auto tUdpTryReceiveEmptyDatagram =
    test("Udp/tryReceiveTellsAnEmptyDatagramFromNone") = []
{
    auto receiver = bindBounded();
    auto sender = bindBounded();

    sender.sendTo(loopback(receiver), {});
    auto datagram = pollUntilQueued(receiver);

    check(datagram.has_value());
    check(datagram && datagram->bytes.empty());
};

auto tUdpTryReceiveBuffer =
    test("Udp/tryReceiveIntoABufferReportsTheSizeAndSender") = []
{
    auto receiver = bindBounded();
    auto sender = bindBounded();
    auto buffer = std::array<char, 64> {};

    sender.sendTo(loopback(receiver), "into a buffer");
    auto received = pollIntoUntilQueued(receiver, buffer);

    check(received.has_value());

    if (!received)
        return;

    check(std::string_view(buffer.data(), received->size) == "into a buffer");
    check(!received->truncated);
    check(received->sender.toAddress() == loopback(sender));
    check(received->sender == eacp::UDP::resolve(loopback(sender)).front());
};

auto tUdpTryReceiveTruncates =
    test("Udp/tryReceiveIntoASmallBufferTruncatesAndSaysSo") = []
{
    auto receiver = bindBounded();
    auto sender = bindBounded();
    auto buffer = std::array<char, 4> {};

    sender.sendTo(loopback(receiver), "truncated");
    auto received = pollIntoUntilQueued(receiver, buffer);

    check(received.has_value());

    if (!received)
        return;

    check(received->truncated);
    check(std::string_view(buffer.data(), received->size) == "trun");
    check(!receiver.tryReceive().has_value());
};

auto tUdpTryReceiveClosed = test("Udp/tryReceiveOnAClosedSocketThrows") = []
{
    auto socket = Socket::bind();
    socket.close();
    check(throwsError([&] { (void) socket.tryReceive(); }));
};

auto tUdpLocalAddress = test("Udp/localAddressReportsTheBoundAddressAndPort") = []
{
    auto socket = Socket::bind();
    check(socket.localAddress() == loopback(socket));
};

auto tUdpBindAddress = test("Udp/bindsToAnExplicitLocalAddress") = []
{
    auto options = boundedOptions();
    options.bindAddress = "127.0.0.1";
    auto receiver = Socket::bind(0, options);

    check(receiver.localAddress() == loopback(receiver));

    bindBounded().sendTo(loopback(receiver), "explicit");
    check(receiver.receive().bytes == "explicit");
};

auto tUdpBindMissingAddress =
    test("Udp/bindingAnAddressThisMachineDoesNotHaveThrows") = []
{
    // 192.0.2.0/24 (TEST-NET-1) is reserved for documentation: no host has it.
    check(throwsError([] { Socket::bind(0, {.bindAddress = "192.0.2.1"}); }));
    check(throwsError(
        [] { Socket::bind(0, {.bindAddress = "eacp-udp-test.invalid"}); }));
};

auto tUdpResolveNumeric = test("Udp/resolveTurnsANumericHostIntoItsBytes") = []
{
    auto found = eacp::UDP::resolve({"127.0.0.1", 9});

    check(found.size() == 1);
    check(found.front().family == Family::ipv4);
    check(found.front().bytes[0] == 127);
    check(found.front().bytes[1] == 0);
    check(found.front().bytes[3] == 1);
    check(found.front().port == 9);
    check(found.front().toAddress() == Address {"127.0.0.1", 9});
};

auto tUdpResolveName = test("Udp/resolveLooksUpAHostName") = []
{
    auto found = eacp::UDP::resolve({"localhost", 9});

    check(!found.empty());

    for (const auto& address: found)
    {
        check(address.family == Family::ipv4);
        check(address.port == 9);
    }
};

auto tUdpResolveFails = test("Udp/resolvingAnUnknownHostThrows") = []
{ check(throwsError([] { eacp::UDP::resolve({"eacp-udp-test.invalid", 9}); })); };

auto tUdpSendResolved = test("Udp/sendToAResolvedAddressArrives") = []
{
    auto receiver = bindBounded();
    auto sender = bindBounded();
    auto destination = eacp::UDP::resolve(loopback(receiver)).front();

    sender.sendTo(destination, "first");
    sender.sendTo(destination, "second");

    auto received = Vector<std::string> {};
    received.add(receiver.receive().bytes);
    received.add(receiver.receive().bytes);

    check(sorted(received) == sorted({"first", "second"}));
};

auto tUdpResolvedFamily = test("Udp/anIpv4SocketRefusesAnIpv6ResolvedAddress") = []
{
    auto socket = Socket::bind();
    auto ipv6Loopback = ResolvedAddress {.family = Family::ipv6, .port = 9};
    ipv6Loopback.bytes[15] = 1;

    check(throwsError([&] { socket.sendTo(ipv6Loopback, "x"); }));
};

auto tUdpAsyncDelivery = test("Udp/Async/deliversADatagramOnTheMainThread") = []
{
    auto receiver = AsyncSocket {};
    auto sender = bindBounded();

    auto got = std::optional<Datagram> {};
    auto onMain = false;

    receiver.onDatagram = [&](Datagram datagram)
    {
        onMain = eacp::Threads::isMainThread();
        got = std::move(datagram);
    };

    sender.sendTo(loopback(receiver), "async hello");

    check(runEventLoopUntil([&] { return got.has_value(); }, asyncPumpTimeout));
    check(onMain);
    check(got->bytes == "async hello");
    check(got->sender == loopback(sender));
    check(receiver.isReceiving());
};

auto tUdpAsyncMany = test("Udp/Async/deliversEveryDatagramOfABurst") = []
{
    constexpr auto count = 100;
    auto receiver = AsyncSocket {};
    auto sender = bindBounded();

    auto received = Vector<std::string> {};
    receiver.onDatagram = [&](Datagram datagram)
    { received.add(std::move(datagram.bytes)); };

    auto sent = Vector<std::string> {};

    for (auto i = 0; i < count; ++i)
    {
        sent.add(eacp::Strings::format("burst-{}", i));
        sender.sendTo(loopback(receiver), sent.back());
    }

    check(runEventLoopUntil([&] { return (int) received.size() == count; },
                            asyncPumpTimeout));
    check(sorted(received) == sorted(sent));
};

auto tUdpAsyncEcho = test("Udp/Async/repliesFromInsideTheCallback") = []
{
    auto server = AsyncSocket {};
    auto client = AsyncSocket {};

    server.onDatagram = [&](Datagram request)
    { server.sendTo(request.sender, "echo: " + request.bytes); };

    auto reply = std::string {};
    client.onDatagram = [&](Datagram datagram) { reply = datagram.bytes; };

    client.sendTo(loopback(server), "ping");

    check(runEventLoopUntil([&] { return !reply.empty(); }, asyncPumpTimeout));
    check(reply == "echo: ping");
};

auto tUdpAsyncConnected = test("Udp/Async/connectedSendReachesThePeer") = []
{
    auto receiver = AsyncSocket {};
    auto sender = AsyncSocket {};
    sender.connect(loopback(receiver));

    auto got = std::string {};
    receiver.onDatagram = [&](Datagram datagram) { got = datagram.bytes; };

    sender.send("connected");

    check(runEventLoopUntil([&] { return !got.empty(); }, asyncPumpTimeout));
    check(got == "connected");
};

auto tUdpAsyncAdopt = test("Udp/Async/adoptsABoundSocket") = []
{
    auto bound = Socket::bind(0, {.receiveTimeout = eacp::Time::MS {1}});
    auto port = bound.port();
    auto receiver = AsyncSocket {std::move(bound)};
    check(receiver.port() == port);

    auto got = std::string {};
    receiver.onDatagram = [&](Datagram datagram) { got = datagram.bytes; };

    // Waits past the adopted socket's 1 ms timeout, which must no longer
    // apply: the reader is still there to hear this.
    pumpIgnoringStops(eacp::Time::MS {50});
    bindBounded().sendTo(loopback(receiver), "adopted");

    check(runEventLoopUntil([&] { return !got.empty(); }, asyncPumpTimeout));
    check(got == "adopted");
    check(receiver.isReceiving());
};

auto tUdpAsyncTeardown = test("Udp/Async/destroyingWhileWaitingReturnsPromptly") = []
{
    auto stillWaiting = eacp::Time::Deadline {wakeWindow};

    {
        auto receiver = AsyncSocket {};
        eacp::Time::sleepMS(20);
    }

    check(!stillWaiting.expired());
};

auto tUdpAsyncDropsPending =
    test("Udp/Async/destroyedWithDeliveriesPendingNeverCallsBack") = []
{
    auto calls = std::make_shared<std::atomic<int>>(0);
    auto sender = bindBounded();

    {
        auto receiver = AsyncSocket {};
        receiver.onDatagram = [calls](Datagram) { ++*calls; };

        sender.sendTo(loopback(receiver), "never delivered");

        // Lets the reader hear it and queue the delivery, without pumping.
        eacp::Time::sleepMS(100);
    }

    pumpIgnoringStops(eacp::Time::MS {100});
    check(calls->load() == 0);
};

} // namespace UdpSocketTests
