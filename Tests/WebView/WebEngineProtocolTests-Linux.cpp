#include <NanoTest/NanoTest.h>

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/UniqueFd.h>
#include <eacp/WebView/WebView/Engine/Protocol.h>
#include <eacp/WebView/WebView/Engine/RemoteEngine-Linux.h>

#include <cerrno>
#include <optional>
#include <string>
#include <sys/socket.h>
#include <utility>
#include <variant>
#include <vector>

// The engine protocol with no engine under it: what the WebView front and a
// WebKit engine say to each other, as frames, and RemoteEngine speaking it to
// a helper process the test plays itself over a socketpair.

using namespace nano;

namespace WebEngineProtocolTests
{
namespace Engine = eacp::Graphics::WebEngine;

constexpr auto loopTimeout = eacp::Time::MS {2000};

Engine::Body bytesFrom(std::initializer_list<int> values)
{
    auto body = Engine::Body {};

    for (auto value: values)
        body.add((std::uint8_t) value);

    return body;
}

Engine::Body everyByte()
{
    auto body = Engine::Body {};

    for (auto value = 0; value < 256; ++value)
        body.add((std::uint8_t) value);

    return body;
}

std::vector<Engine::Command> everyCommand()
{
    auto create = Engine::CreateView {};
    create.schemes = {"app", "local-audio"};
    create.userAgent = "eacp-test";
    create.ephemeralSession = true;
    create.debugConsole = false;
    create.transparentBackground = true;
    create.defaultContextMenu = false;
    create.promptForMediaCapture = true;

    auto head = Engine::SchemeResponseHead {};
    head.id = 7;
    head.statusCode = 206;
    head.mimeType = "audio/wav";
    head.headers = {{"Accept-Ranges", "bytes"}, {"Content-Range", "bytes 0-9/100"}};
    head.contentLength = 10;

    return {create,
            Engine::LoadURL {"app://local/index.html#/route?x=1"},
            Engine::LoadHTML {"<p>\"quoted\" \\ \n\té</p>", ""},
            Engine::GoBack {},
            Engine::GoForward {},
            Engine::Reload {},
            Engine::StopLoading {},
            Engine::EvaluateScript {42, "document.title"},
            Engine::AddUserScript {"window.x = 1;", false},
            Engine::AddMessageHandler {"__eacpBridge"},
            Engine::RemoveMessageHandler {"__eacpBridge"},
            Engine::SetZoom {1.25},
            Engine::TakeSnapshot {9},
            Engine::FocusContent {false},
            head,
            Engine::SchemeResponseData {7, everyByte()},
            Engine::SchemeResponseEnd {7},
            Engine::SchemeResponseFail {8, "Resource not found"},
            Engine::Shutdown {},
            Engine::EmbedInto {0x2c00003},
            Engine::SetViewSize {640, 480},
            Engine::SetScale {1.5}};
}

std::vector<Engine::Event> everyEvent()
{
    auto request = Engine::SchemeRequest {};
    request.id = 3;
    request.url = "local-audio://host/a%20b.wav";
    request.method = "GET";
    request.headers = {{"Range", "bytes=100-"}};

    return {
        Engine::ViewCreated {0x1a00007},
        Engine::ViewFailed {"no display"},
        Engine::NavigationStarted {"app://local/index.html"},
        Engine::NavigationFinished {"app://local/index.html"},
        Engine::NavigationFailed {"https://x.invalid/", "Cannot resolve"},
        Engine::NavigationStateChanged {"app://local/", "Title", true, false, true},
        Engine::TitleChanged {"Title"},
        Engine::ScriptMessage {"__eacpBridge", "{\"a\":[1,2]}", "app://local/"},
        Engine::ScriptResult {42, "3", ""},
        Engine::SnapshotResult {9, "", bytesFrom({0x89, 'P', 'N', 'G', 0, 0xff})},
        request,
        Engine::SchemeDataWanted {3},
        Engine::SchemeRequestCancelled {3},
        Engine::ExternalURLRequested {"mailto:someone@example.com"},
        Engine::PopupRequested {"https://example.com/"},
        Engine::CloseRequested {},
        Engine::DownloadFinished {"/home/user/Downloads/file(2).zip"},
        Engine::DownloadFailed {"cancelled"},
        Engine::WebProcessTerminated {"the web process crashed"},
        Engine::ContentFocusChanged {true},
        Engine::UnhandledKey {0xffbf, 68, 0x4, true, ""}};
}

Engine::Frame onlyFrameOf(const std::string& bytes)
{
    auto reader = Engine::FrameReader {};
    reader.append(bytes);

    auto frame = reader.next();
    check(frame.has_value());
    check(!reader.next().has_value());
    return frame.value_or(Engine::Frame {});
}

auto tEveryCommandRoundTrips = test("WebEngineProtocol/everyCommandRoundTrips") = []
{
    auto commands = everyCommand();
    check(commands.size() == std::variant_size_v<Engine::Command>);

    for (auto& command: commands)
    {
        auto encoded = Engine::encodeFrame(command);
        auto decoded = Engine::decodeCommand(onlyFrameOf(encoded));

        check(decoded.has_value());

        if (decoded)
        {
            check(decoded->index() == command.index());
            check(Engine::encodeFrame(*decoded) == encoded);
        }
    }
};

auto tEveryEventRoundTrips = test("WebEngineProtocol/everyEventRoundTrips") = []
{
    auto events = everyEvent();
    check(events.size() == std::variant_size_v<Engine::Event>);

    for (auto& event: events)
    {
        auto encoded = Engine::encodeFrame(event);
        auto decoded = Engine::decodeEvent(onlyFrameOf(encoded));

        check(decoded.has_value());

        if (decoded)
        {
            check(decoded->index() == event.index());
            check(Engine::encodeFrame(*decoded) == encoded);
        }
    }
};

auto tBodyTravelsRaw = test("WebEngineProtocol/bodyTravelsRawBesideTheJson") = []
{
    auto command = Engine::Command {Engine::SchemeResponseData {5, everyByte()}};
    auto frame = onlyFrameOf(Engine::encodeFrame(command));

    check(frame.body == everyByte());
    check(!eacp::Strings::contains(frame.json, "body"));

    auto decoded = Engine::decodeCommand(frame);
    check(decoded.has_value());

    if (auto* data =
            decoded ? std::get_if<Engine::SchemeResponseData>(&*decoded) : nullptr)
    {
        check(data->id == 5);
        check(data->body == everyByte());
    }
    else
    {
        check(false);
    }
};

auto tReaderReassemblesSplitFrames =
    test("WebEngineProtocol/readerReassemblesFramesFedAByteAtATime") = []
{
    auto stream = std::string {};

    for (auto& event: everyEvent())
        stream += Engine::encodeFrame(event);

    auto reader = Engine::FrameReader {};
    auto decoded = std::vector<Engine::Event> {};

    for (auto byte: stream)
    {
        reader.append(std::string_view {&byte, 1});

        while (auto frame = reader.next())
            if (auto event = Engine::decodeEvent(std::move(*frame)))
                decoded.push_back(std::move(*event));
    }

    check(!reader.hasFailed());
    check(decoded.size() == everyEvent().size());

    auto expected = everyEvent();

    for (auto index = std::size_t {0}; index < decoded.size(); ++index)
        check(Engine::encodeFrame(decoded[index])
              == Engine::encodeFrame(expected[index]));
};

auto tOversizedHeaderFailsTheReader =
    test("WebEngineProtocol/anImplausibleLengthFailsTheReaderForGood") = []
{
    auto reader = Engine::FrameReader {};
    reader.append(std::string {"\xff\xff\xff\xff\x00\x00\x00\x00", 8});

    check(!reader.next().has_value());
    check(reader.hasFailed());

    reader.append(Engine::encodeFrame(Engine::Command {Engine::Reload {}}));
    check(!reader.next().has_value());
};

auto tUnknownMessagesDecodeToNothing =
    test("WebEngineProtocol/unknownOrMalformedMessagesDecodeToNothing") = []
{
    check(!Engine::decodeCommand({"{\"NotACommand\":{}}", {}}).has_value());
    check(!Engine::decodeCommand({"{not json", {}}).has_value());
    check(!Engine::decodeCommand({"[1,2,3]", {}}).has_value());
    check(
        !Engine::decodeCommand({"{\"LoadURL\":{},\"Reload\":{}}", {}}).has_value());

    auto loadFrame =
        onlyFrameOf(Engine::encodeFrame(Engine::Command {Engine::LoadURL {"x"}}));
    check(!Engine::decodeEvent(loadFrame).has_value());
};

// --- RemoteEngine, with the test as the helper ---------------------------------

struct SocketPair
{
    SocketPair()
    {
        int fds[2] {-1, -1};
        auto made = ::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds);
        check(made == 0);

        engineEnd.reset(fds[0]);
        helper.reset(fds[1]);
        eacp::Posix::setNonBlocking(helper.get());
    }

    // RemoteEngine owns this end from here on.
    int takeEngineEnd() { return engineEnd.release(); }

    int helperEnd() const { return helper.get(); }

    void closeHelperEnd() { helper.reset(); }

    void write(const std::string& bytes) const
    {
        auto offset = std::size_t {0};

        while (offset < bytes.size())
        {
            auto written = ::send(helper.get(),
                                  bytes.data() + offset,
                                  bytes.size() - offset,
                                  MSG_NOSIGNAL);

            if (written > 0)
                offset += (std::size_t) written;
            else if (written < 0 && !eacp::Posix::wouldBlock(errno)
                     && errno != EINTR)
                return;
        }
    }

    // Reads whatever is there into `reader` without blocking.
    void drainInto(Engine::FrameReader& reader) const
    {
        char buffer[65536];

        for (;;)
        {
            auto got = ::recv(helper.get(), buffer, sizeof(buffer), 0);

            if (got <= 0)
                return;

            reader.append({buffer, (std::size_t) got});
        }
    }

    eacp::Posix::UniqueFd engineEnd;
    eacp::Posix::UniqueFd helper;
};

std::optional<Engine::Command> nextCommand(SocketPair& sockets,
                                           Engine::FrameReader& reader)
{
    auto command = std::optional<Engine::Command> {};

    eacp::Threads::runEventLoopUntil(
        [&]
        {
            sockets.drainInto(reader);

            if (auto frame = reader.next())
                command = Engine::decodeCommand(std::move(*frame));

            return command.has_value();
        },
        loopTimeout);

    return command;
}

auto tRemoteEngineWritesCommands =
    test("WebEngineProtocol/remoteEngineWritesCommandsAsFrames") = []
{
    auto sockets = SocketPair {};
    auto engine = Engine::RemoteEngine {sockets.takeEngineEnd()};
    auto reader = Engine::FrameReader {};

    engine.send(Engine::LoadURL {"app://local/index.html"});

    auto command = nextCommand(sockets, reader);
    check(command.has_value());

    auto* load = command ? std::get_if<Engine::LoadURL>(&*command) : nullptr;
    check(load != nullptr && load->url == "app://local/index.html");
};

auto tRemoteEngineQueuesWhatTheSocketWillNotTake =
    test("WebEngineProtocol/remoteEngineQueuesALargeFrameWithoutBlocking") = []
{
    auto sockets = SocketPair {};
    auto engine = Engine::RemoteEngine {sockets.takeEngineEnd()};
    auto reader = Engine::FrameReader {};

    auto body = Engine::Body {};
    body.resize(8 * 1024 * 1024);

    for (auto index = 0; index < body.size(); ++index)
        body[index] = (std::uint8_t) (index * 31);

    engine.send(Engine::SchemeResponseData {11, body});
    engine.send(Engine::SchemeResponseEnd {11});

    auto first = nextCommand(sockets, reader);
    auto second = nextCommand(sockets, reader);

    auto* data = first ? std::get_if<Engine::SchemeResponseData>(&*first) : nullptr;
    check(data != nullptr && data->id == 11 && data->body == body);
    check(second && std::holds_alternative<Engine::SchemeResponseEnd>(*second));
};

auto tRemoteEngineDeliversEvents =
    test("WebEngineProtocol/remoteEngineDeliversEventsOnTheLoop") = []
{
    auto sockets = SocketPair {};
    auto engine = Engine::RemoteEngine {sockets.takeEngineEnd()};
    auto received = std::vector<Engine::Event> {};

    engine.onEvent = [&](Engine::Event event)
    { received.push_back(std::move(event)); };

    sockets.write(
        Engine::encodeFrame(Engine::Event {Engine::NavigationStarted {"a"}})
        + Engine::encodeFrame(Engine::Event {Engine::TitleChanged {"b"}}));

    auto both = eacp::Threads::runEventLoopUntil(
        [&] { return received.size() == 2; }, loopTimeout);
    check(both);

    if (received.size() == 2)
    {
        check(std::holds_alternative<Engine::NavigationStarted>(received[0]));
        check(std::holds_alternative<Engine::TitleChanged>(received[1]));
    }
};

auto tRemoteEngineReportsTheHelperGone =
    test("WebEngineProtocol/remoteEngineReportsAClosedHelperOnce") = []
{
    auto sockets = SocketPair {};
    auto engine = Engine::RemoteEngine {sockets.takeEngineEnd()};
    auto disconnects = 0;

    engine.onDisconnected = [&] { ++disconnects; };
    sockets.closeHelperEnd();

    auto gone = eacp::Threads::runEventLoopUntil([&] { return disconnects > 0; },
                                                 loopTimeout);

    check(gone);
    check(!engine.isConnected());

    engine.send(Engine::Reload {});
    eacp::Threads::runEventLoopFor(eacp::Time::MS {50});
    check(disconnects == 1);
};

auto tRemoteEngineMayBeDestroyedFromAnEvent =
    test("WebEngineProtocol/remoteEngineMayBeDestroyedFromInsideOnEvent") = []
{
    auto sockets = SocketPair {};
    auto engine = std::optional<Engine::RemoteEngine> {};
    engine.emplace(sockets.takeEngineEnd());
    auto received = 0;

    engine->onEvent = [&](Engine::Event)
    {
        ++received;
        engine.reset();
    };

    sockets.write(Engine::encodeFrame(Engine::Event {Engine::CloseRequested {}})
                  + Engine::encodeFrame(Engine::Event {Engine::CloseRequested {}}));

    eacp::Threads::runEventLoopUntil([&] { return !engine.has_value(); },
                                     loopTimeout);
    eacp::Threads::runEventLoopFor(eacp::Time::MS {50});

    check(!engine.has_value());
    check(received == 1);
};
} // namespace WebEngineProtocolTests
