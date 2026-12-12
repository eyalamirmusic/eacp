// Both ends of the WebSocket API in one process: a server and a client
// holding a short conversation, printed as it happens.
//
//   WebSocketDemo                        both ends, over an ephemeral port
//   WebSocketDemo --serve [--port PORT]  echo server on loopback (8765)
//   WebSocketDemo --serve [PORT]         the same
//   WebSocketDemo --connect URL [MSG]    one message to a server, one reply
//
// Talk to --serve from a browser console:
//
//   const ws = new WebSocket("ws://localhost:8765");
//   ws.onmessage = e => console.log(e.data);
//   ws.send("hi");
//
// or from a second copy of this app:
//
//   WebSocketDemo --connect ws://localhost:8765 hi
//
// wss:// needs nothing extra on macOS and Windows; on Linux it works only
// where libcurl was built with WebSocket support.

#include <Gallery/Demo.h>
#include <eacp/Core/App/Args.h>
#include <eacp/Network/Network.h>

#include <set>
#include <string>

namespace WebSocketDemoDemo
{
using namespace eacp;

namespace
{
constexpr auto demoTimeout = Time::MS {10000};

std::string described(const WebSocket::Message& message)
{
    if (message.type == WebSocket::MessageType::binary)
        return Strings::format("{} binary bytes", message.data.size());

    return "\"" + message.data + "\"";
}

std::string described(const WebSocket::CloseStatus& status)
{
    return Strings::format("{} \"{}\"", status.code, status.reason);
}

std::string named(WebSocket::ClientId client)
{
    return Strings::format("client {}", client);
}

bool clientIsSupported()
{
    if (WebSocket::Connection::isSupported())
        return true;

    Console::print("WebSocket client unsupported on this platform's HTTP stack");
    return false;
}

// The client and the server are made with their callbacks, so a callback
// reaches the end it belongs to through here rather than through capture.
struct Dialogue
{
    WebSocket::Server* server = nullptr;
    WebSocket::Connection* client = nullptr;
    int repliesWanted = 2;
    bool clientClosed = false;
    bool serverSawTheLeaving = false;
    bool failed = false;
};

bool dialogueIsOver(const Dialogue& dialogue)
{
    return dialogue.failed
           || (dialogue.clientClosed && dialogue.serverSawTheLeaving);
}

void endDialogueWhenBothEndsAreDone(Dialogue& dialogue)
{
    if (dialogueIsOver(dialogue))
        Threads::stopEventLoop();
}

WebSocket::ServerCallbacks dialogueServerCallbacks(Dialogue& dialogue)
{
    auto callbacks = WebSocket::ServerCallbacks();

    callbacks.onConnect =
        [](WebSocket::ClientId id, const WebSocket::Handshake& handshake)
    {
        Console::print("server: " + named(id) + " opened " + handshake.path
                       + " as \"" + handshake.protocol + "\"");
    };

    callbacks.onMessage =
        [&dialogue](WebSocket::ClientId id, const WebSocket::Message& message)
    {
        Console::print("server: heard " + described(message) + " from " + named(id));

        if (message.type == WebSocket::MessageType::binary)
            dialogue.server->send(
                id, Strings::format("{} bytes received", message.data.size()));
        else
            dialogue.server->send(id, "server got: " + message.data);
    };

    callbacks.onDisconnect =
        [&dialogue](WebSocket::ClientId id, const WebSocket::CloseStatus& status)
    {
        Console::print("server: " + named(id) + " left with " + described(status));
        dialogue.serverSawTheLeaving = true;
        endDialogueWhenBothEndsAreDone(dialogue);
    };

    callbacks.onError = [&dialogue](const std::string& error)
    {
        Console::print("server: error " + error);
        dialogue.failed = true;
        endDialogueWhenBothEndsAreDone(dialogue);
    };

    return callbacks;
}

WebSocket::Callbacks dialogueClientCallbacks(Dialogue& dialogue)
{
    auto callbacks = WebSocket::Callbacks();

    callbacks.onOpen = [&dialogue](const std::string& protocol)
    {
        Console::print("client: open, the server picked \"" + protocol + "\"");
        Console::print("client: sending \"hello\"");
        dialogue.client->send("hello");
        Console::print("client: sending 5 binary bytes");
        dialogue.client->sendBinary(std::string(5, '\x2a'));
    };

    callbacks.onMessage = [&dialogue](const WebSocket::Message& message)
    {
        Console::print("client: heard " + described(message));

        if (--dialogue.repliesWanted == 0)
        {
            Console::print("client: closing with 1000 \"done\"");
            dialogue.client->close(1000, "done");
        }
    };

    callbacks.onClose = [&dialogue](const WebSocket::CloseStatus& status)
    {
        Console::print("client: closed with " + described(status));
        dialogue.clientClosed = true;
        endDialogueWhenBothEndsAreDone(dialogue);
    };

    callbacks.onError = [&dialogue](const std::string& error)
    {
        Console::print("client: error: " + error);
        dialogue.failed = true;
        endDialogueWhenBothEndsAreDone(dialogue);
    };

    return callbacks;
}

int runBothEnds()
{
    auto dialogue = Dialogue();
    auto options = WebSocket::ServerOptions();
    options.protocols = {"demo"};

    auto server = WebSocket::Server {dialogueServerCallbacks(dialogue), options};
    dialogue.server = &server;

    if (!server.listen(0))
    {
        Console::print("server: could not bind an ephemeral port");
        return 1;
    }

    auto address = Strings::format("ws://127.0.0.1:{}/demo", server.boundPort());
    Console::print("server: listening on " + address);

    if (!clientIsSupported())
        return 1;

    auto clientOptions = WebSocket::Options();
    clientOptions.protocols = {"demo"};

    Console::print("client: connecting to " + address);

    auto client = WebSocket::Connection {
        address, dialogueClientCallbacks(dialogue), clientOptions};
    dialogue.client = &client;

    auto over = [&dialogue] { return dialogueIsOver(dialogue); };
    auto ended = Threads::runEventLoopUntil(over, demoTimeout);
    server.stop();

    if (!ended)
    {
        Console::print("timed out waiting for the dialogue to finish");
        return 1;
    }

    return dialogue.failed ? 1 : 0;
}

int runEchoServer(std::uint16_t port)
{
    WebSocket::Server* live = nullptr;
    auto connected = std::set<WebSocket::ClientId>();
    auto failed = false;
    auto callbacks = WebSocket::ServerCallbacks();

    callbacks.onConnect = [&live, &connected](WebSocket::ClientId id,
                                              const WebSocket::Handshake& handshake)
    {
        Console::print("server: " + named(id) + " joined from " + handshake.peerHost
                       + ", asking for " + handshake.path);

        for (auto other: connected)
            live->send(other, Strings::format("{} joined", id));

        connected.insert(id);
    };

    callbacks.onMessage =
        [&live](WebSocket::ClientId id, const WebSocket::Message& message)
    {
        Console::print("server: echoing " + described(message) + " to " + named(id));

        if (message.type == WebSocket::MessageType::binary)
            live->sendBinary(id, message.data);
        else
            live->send(id, message.data);
    };

    callbacks.onDisconnect =
        [&live, &connected](WebSocket::ClientId id,
                            const WebSocket::CloseStatus& status)
    {
        Console::print("server: " + named(id) + " left with " + described(status));
        connected.erase(id);
        live->broadcast(Strings::format("{} left", id));
    };

    callbacks.onError = [&failed](const std::string& error)
    {
        Console::print("server: error " + error);
        failed = true;
        Threads::stopEventLoop();
    };

    auto server = WebSocket::Server {callbacks};
    live = &server;

    if (!server.listen(port))
    {
        Console::print(Strings::format("server: could not listen on port {}", port));
        return 1;
    }

    Console::print(
        Strings::format("server: listening on ws://localhost:{} (ctrl-c to stop)",
                        server.boundPort()));

    Threads::runEventLoop();
    return failed ? 1 : 0;
}

int runOneMessageClient(const std::string& url, const std::string& message)
{
    if (!clientIsSupported())
        return 1;

    WebSocket::Connection* live = nullptr;
    auto failed = false;
    auto finished = false;
    auto closing = false;
    auto callbacks = WebSocket::Callbacks();

    callbacks.onOpen = [&live, &message](const std::string& protocol)
    {
        Console::print("client: open, protocol \"" + protocol + "\"");
        Console::print("client: sending \"" + message + "\"");
        live->send(message);
    };

    callbacks.onMessage = [&live, &closing](const WebSocket::Message& reply)
    {
        Console::print("client: heard " + described(reply));

        if (closing)
            return;

        closing = true;
        Console::print("client: closing with 1000 \"done\"");
        live->close(1000, "done");
    };

    callbacks.onClose = [&finished](const WebSocket::CloseStatus& status)
    {
        Console::print("client: closed with " + described(status));
        finished = true;
        Threads::stopEventLoop();
    };

    callbacks.onError = [&failed](const std::string& error)
    {
        Console::print("client: error: " + error);
        failed = true;
    };

    Console::print("client: connecting to " + url);

    auto connection = WebSocket::Connection {url, callbacks};
    live = &connection;

    auto over = [&finished, &failed] { return finished || failed; };

    if (!Threads::runEventLoopUntil(over, demoTimeout))
    {
        Console::print("client: timed out");
        return 1;
    }

    return failed ? 1 : 0;
}
} // namespace
} // namespace WebSocketDemoDemo

EACP_DEMO(WebSocketDemo)
{
    auto serve = false;
    auto port = std::optional<std::uint16_t> {};
    auto url = std::string {};
    auto trailing = std::string {};

    auto cli = Args::Parser {
        "WebSocketDemo",
        "Both ends of the WebSocket API in one process: with no options, a server "
        "and a client hold a short conversation over an ephemeral port."};

    cli.flag("--serve", serve, "run an echo server on loopback");
    cli.option("--port", port, "the port --serve listens on")
        .atLeast(1)
        .defaultText("8765");
    cli.option("--connect", url, "send one message to a server, print the reply")
        .hint("<url>");
    cli.positional(trailing,
                   "PORT|MESSAGE",
                   "after --serve, the port; after --connect, the message")
        .defaultText("hello");

    if (auto code = cli.exitCodeFor(cli.parse(argc, argv)))
        return *code;

    if (serve && !url.empty())
        return cli.fail("--serve and --connect cannot be combined");

    if (serve)
    {
        if (!trailing.empty())
        {
            auto trailingPort = Strings::tryParse<std::uint16_t>(trailing);

            if (!trailingPort || *trailingPort == 0)
                return cli.fail("PORT must be from 1 to 65535, not '" + trailing
                                + "'");

            port = *trailingPort;
        }

        return runEchoServer(port.value_or(8765));
    }

    if (port)
        return cli.fail("--port needs --serve");

    if (!url.empty())
        return runOneMessageClient(url, trailing.empty() ? "hello" : trailing);

    if (!trailing.empty())
        return cli.fail("'" + trailing + "' needs --serve or --connect");

    return runBothEnds();
}
