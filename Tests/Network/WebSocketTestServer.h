#pragma once

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/Network/Network.h>
#include <eacp/Network/WebSocket/Protocol.h>

#include <atomic>
#include <map>
#include <optional>
#include <string>

// What the server does once a client is on the far end. Everything here is a
// scenario some test needs and no live server would ever do on purpose.
struct WebSocketTestServerOptions
{
    // Answer the upgrade with a 404 instead of a 101.
    bool rejectHandshake = false;

    // Accept the TCP connection and then say nothing at all.
    bool stall = false;

    // A message pushed the moment the handshake is answered.
    std::string greeting;

    // Send that greeting as three continuation-linked frames.
    bool fragmentGreeting = false;

    bool pingAfterHandshake = false;

    bool closeAfterHandshake = false;
    int closeCode = 1000;
    std::string closeReason;

    // Take the client's close frame, answer neither it nor anything else, and
    // hold the socket open until release() - the peer a closing handshake has
    // to be bounded against.
    bool stallOnClose = false;
};

// A single-threaded RFC 6455 server built on TCP::Listener and Protocol.h -
// enough of one to prove a client speaks the protocol, and no more. It serves
// one connection at a time, records what it saw for the test to assert on,
// and works to short timeouts so a wedged case fails in seconds.
class WebSocketTestServer
{
public:
    using Frame = eacp::WebSocket::Protocol::Frame;
    using Opcode = eacp::WebSocket::Protocol::Opcode;
    using Peer = eacp::TCP::Connection;

    explicit WebSocketTestServer(WebSocketTestServerOptions optionsToUse = {})
        : options(std::move(optionsToUse))
        , listener(eacp::TCP::Listener::bind(0, serverTimeouts()))
        , boundPort(listener.port())
    {
        worker.start([this] { run(); });
    }

    ~WebSocketTestServer()
    {
        stopping.store(true);
        listener.interrupt();

        {
            auto lock = eacp::Threads::ScopedLock(peerMutex);

            if (current != nullptr)
                current->interrupt();
        }

        worker.join();
    }

    WebSocketTestServer(const WebSocketTestServer&) = delete;
    WebSocketTestServer& operator=(const WebSocketTestServer&) = delete;

    std::string url() const
    {
        return eacp::Strings::format("ws://127.0.0.1:{}", boundPort);
    }

    // Header names are matched case-insensitively, as HTTP spells them.
    std::string requestHeader(const std::string& name) const
    {
        auto lock = eacp::Threads::ScopedLock(mutex);
        auto found = requestHeaders.find(eacp::Strings::toLower(name));
        return found != requestHeaders.end() ? found->second : std::string();
    }

    eacp::Vector<std::string> messages() const
    {
        auto lock = eacp::Threads::ScopedLock(mutex);
        return received;
    }

    int messageCount() const
    {
        auto lock = eacp::Threads::ScopedLock(mutex);
        return received.size();
    }

    bool sawHandshake() const { return handshakeDone.load(); }
    bool sawPong() const { return pongSeen.load(); }
    bool sawClose() const { return closeSeen.load(); }
    bool sawDisconnect() const { return disconnectSeen.load(); }

    // The client's own end of the stream, as opposed to a frame loop that
    // ended for any other reason.
    bool sawPeerEnd() const { return peerEndSeen.load(); }

    // Lets a stalled connection go, so a test need not wait out teardown.
    void release() { released.store(true); }

    eacp::WebSocket::CloseStatus closeStatus() const
    {
        auto lock = eacp::Threads::ScopedLock(mutex);
        return closeFromClient;
    }

private:
    static eacp::TCP::Timeouts serverTimeouts()
    {
        return {eacp::Time::MS {200}, eacp::Time::MS {300}};
    }

    static eacp::Time::MS requestHeadTimeout() { return eacp::Time::MS {10000}; }

    static std::string_view trimmed(std::string_view text)
    {
        return eacp::Strings::trimmedView(text, " \t");
    }

    void run()
    {
        while (!stopping.load())
        {
            auto peer = std::optional<Peer>();

            try
            {
                peer = listener.accept();
            }
            catch (const eacp::TCP::Error&)
            {
                continue;
            }

            if (!watch(*peer))
                return;

            try
            {
                serve(*peer);
            }
            catch (const std::exception&)
            {
                noteDisconnect();
            }

            unwatch();
        }
    }

    bool watch(Peer& peer)
    {
        auto lock = eacp::Threads::ScopedLock(peerMutex);

        if (stopping.load())
            return false;

        current = &peer;
        return true;
    }

    void unwatch()
    {
        auto lock = eacp::Threads::ScopedLock(peerMutex);
        current = nullptr;
    }

    void serve(Peer& peer)
    {
        assembly.clear();
        assemblyOpcode = Opcode::text;
        closeSent = false;

        if (options.stall)
        {
            while (!stopping.load())
                eacp::Time::sleepMS(20);

            return;
        }

        if (!readRequestHead(peer))
            return;

        if (options.rejectHandshake)
        {
            peer.send("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n"
                      "Connection: close\r\n\r\n");
            return;
        }

        if (!isWebSocketUpgrade())
            return;

        peer.send(handshakeResponse());
        handshakeDone.store(true);

        afterHandshake(peer);
        frameLoop(peer);
        noteDisconnect();
    }

    bool readRequestHead(Peer& peer)
    {
        auto headers = std::map<std::string, std::string>();
        auto deadline = eacp::Time::Deadline {requestHeadTimeout()};

        for (auto line = 0; line < 64; ++line)
        {
            auto text = std::string();

            if (!readRequestLine(peer, text, deadline))
                return false;

            if (text.empty())
            {
                auto lock = eacp::Threads::ScopedLock(mutex);
                requestHeaders = std::move(headers);
                return true;
            }

            auto view = std::string_view(text);
            auto colon = view.find(':');

            if (colon != std::string_view::npos)
                headers[eacp::Strings::toLower(trimmed(view.substr(0, colon)))] =
                    std::string(trimmed(view.substr(colon + 1)));
        }

        return false;
    }

    // The I/O timeout is a slice to look at stopping between, not a limit:
    // on a loaded machine the client can be accepted by the kernel well over
    // a slice before it gets to send its request.
    bool readRequestLine(Peer& peer,
                         std::string& line,
                         const eacp::Time::Deadline& deadline)
    {
        while (!stopping.load() && !deadline.expired())
        {
            try
            {
                line = peer.receiveLine();
                return true;
            }
            catch (const eacp::TCP::TimeoutError&)
            {
                continue;
            }
            catch (const eacp::TCP::Error&)
            {
                return false;
            }
        }

        return false;
    }

    bool isWebSocketUpgrade() const
    {
        return eacp::Strings::equalsCaseInsensitive(requestHeader("upgrade"),
                                                    "websocket")
               && requestHeader("sec-websocket-version") == "13"
               && !requestHeader("sec-websocket-key").empty();
    }

    std::string firstOfferedProtocol() const
    {
        auto offered = requestHeader("sec-websocket-protocol");

        if (offered.empty())
            return {};

        auto comma = offered.find(',');
        auto first = std::string_view(offered).substr(0, comma);
        return std::string(trimmed(first));
    }

    std::string handshakeResponse() const
    {
        auto key = requestHeader("sec-websocket-key");

        auto response = std::string("HTTP/1.1 101 Switching Protocols\r\n"
                                    "Upgrade: websocket\r\n"
                                    "Connection: Upgrade\r\n");

        response += "Sec-WebSocket-Accept: "
                    + eacp::WebSocket::Protocol::acceptKeyFor(key) + "\r\n";

        auto chosen = firstOfferedProtocol();

        if (!chosen.empty())
            response += "Sec-WebSocket-Protocol: " + chosen + "\r\n";

        return response + "\r\n";
    }

    void afterHandshake(Peer& peer)
    {
        if (!options.greeting.empty())
            sendGreeting(peer);

        if (options.pingAfterHandshake)
            sendFrame(peer, {Opcode::ping, true, "server-ping"});

        if (options.closeAfterHandshake)
        {
            auto payload = eacp::WebSocket::Protocol::encodeClose(
                options.closeCode, options.closeReason);

            sendFrame(peer, {Opcode::close, true, payload});
            closeSent = true;
        }
    }

    void sendGreeting(Peer& peer)
    {
        if (!options.fragmentGreeting)
        {
            sendFrame(peer, {Opcode::text, true, options.greeting});
            return;
        }

        auto third = options.greeting.size() / 3;

        sendFrame(peer, {Opcode::text, false, options.greeting.substr(0, third)});
        sendFrame(
            peer,
            {Opcode::continuation, false, options.greeting.substr(third, third)});
        sendFrame(peer,
                  {Opcode::continuation, true, options.greeting.substr(2 * third)});
    }

    void frameLoop(Peer& peer)
    {
        auto buffer = std::string();

        while (!stopping.load())
        {
            auto chunk = std::string();

            try
            {
                chunk = peer.receive(65536);
            }
            catch (const eacp::TCP::TimeoutError&)
            {
                continue;
            }
            catch (const eacp::TCP::Error&)
            {
                notePeerEnd();
                return;
            }

            if (chunk.empty())
            {
                notePeerEnd();
                return;
            }

            buffer += chunk;

            if (!drainFrames(peer, buffer))
                return;
        }
    }

    bool drainFrames(Peer& peer, std::string& buffer)
    {
        while (true)
        {
            auto decoded = std::optional<eacp::WebSocket::Protocol::Decoded>();

            try
            {
                decoded = eacp::WebSocket::Protocol::decode(buffer);
            }
            catch (const eacp::WebSocket::Protocol::Error&)
            {
                noteDisconnect();
                return false;
            }

            if (!decoded.has_value())
                return true;

            buffer.erase(0, (std::size_t) decoded->consumed);

            if (!handleFrame(peer, decoded->frame))
                return false;
        }
    }

    bool handleFrame(Peer& peer, const Frame& frame)
    {
        switch (frame.opcode)
        {
            case Opcode::continuation:
                assembly += frame.payload;

                if (frame.fin)
                {
                    echo(peer, assemblyOpcode, assembly);
                    assembly.clear();
                }

                return true;

            case Opcode::text:
            case Opcode::binary:
                if (!frame.fin)
                {
                    assemblyOpcode = frame.opcode;
                    assembly = frame.payload;
                    return true;
                }

                echo(peer, frame.opcode, frame.payload);
                return true;

            case Opcode::ping:
                sendFrame(peer, {Opcode::pong, true, frame.payload});
                return true;

            case Opcode::pong:
                pongSeen.store(true);
                return true;

            case Opcode::close:
                noteClose(frame.payload);

                if (options.stallOnClose)
                    return stallHoldingTheSocket(peer);

                if (!closeSent)
                    sendFrame(peer, {Opcode::close, true, frame.payload});

                return false;
        }

        return true;
    }

    // Says nothing back and closes nothing, but keeps reading, so the client
    // giving up on the handshake still shows as the end of the stream it is.
    bool stallHoldingTheSocket(Peer& peer)
    {
        while (!stopping.load() && !released.load())
        {
            try
            {
                if (peer.receive(1024).empty())
                {
                    notePeerEnd();
                    return false;
                }
            }
            catch (const eacp::TCP::TimeoutError&)
            {
                continue;
            }
            catch (const eacp::TCP::Error&)
            {
                notePeerEnd();
                return false;
            }
        }

        return false;
    }

    void echo(Peer& peer, Opcode opcode, const std::string& payload)
    {
        {
            auto lock = eacp::Threads::ScopedLock(mutex);
            received.push_back(payload);
        }

        sendFrame(peer, {opcode, true, payload});
    }

    void sendFrame(Peer& peer, const Frame& frame)
    {
        peer.send(eacp::WebSocket::Protocol::encode(frame, false));
    }

    void noteClose(const std::string& payload)
    {
        auto status = eacp::WebSocket::CloseStatus();

        try
        {
            status = eacp::WebSocket::Protocol::decodeClose(payload);
        }
        catch (const eacp::WebSocket::Protocol::Error&)
        {
            status = {1002, {}};
        }

        {
            auto lock = eacp::Threads::ScopedLock(mutex);
            closeFromClient = status;
        }

        closeSeen.store(true);
    }

    void notePeerEnd()
    {
        peerEndSeen.store(true);
        noteDisconnect();
    }

    void noteDisconnect() { disconnectSeen.store(true); }

    WebSocketTestServerOptions options;
    eacp::TCP::Listener listener;
    std::uint16_t boundPort = 0;

    mutable eacp::Threads::Mutex mutex;
    std::map<std::string, std::string> requestHeaders;
    eacp::Vector<std::string> received;
    eacp::WebSocket::CloseStatus closeFromClient;

    std::atomic<bool> stopping {false};
    std::atomic<bool> handshakeDone {false};
    std::atomic<bool> pongSeen {false};
    std::atomic<bool> closeSeen {false};
    std::atomic<bool> disconnectSeen {false};
    std::atomic<bool> peerEndSeen {false};
    std::atomic<bool> released {false};

    std::string assembly;
    Opcode assemblyOpcode = Opcode::text;
    bool closeSent = false;

    eacp::Threads::Mutex peerMutex;
    Peer* current = nullptr;

    eacp::Threads::Thread worker;
};
