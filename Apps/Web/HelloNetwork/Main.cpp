#include <Gallery/Checks.h>
#include <eacp/Core/Core.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/Network/HTTP/HttpProtocol.h>
#include <eacp/Network/Network.h>

using namespace eacp;

// The web's network client against Tests/Network/Web/TestServer.mjs (its URL
// the last argument), used as an app uses it: nothing blocks. In a browser
// (HelloNetwork-run, or the HelloNetworkHeadless ctest entry) it exercises
// the browser's own rules - CORS, forbidden headers, opaque redirects - which
// the node-run suites cannot.
namespace
{
using Done = Gallery::CheckDone;
using Gallery::CheckResult;

constexpr auto answerLimit = Time::MS {10000};
constexpr auto downloadSize = 300000;

std::string describe(const HTTP::Response& response)
{
    if (!response.error.empty())
        return response.error;

    return Strings::format("status {}", response.statusCode);
}

std::string pattern(int size)
{
    auto bytes = std::string((std::size_t) size, '\0');

    for (auto i = 0; i < size; ++i)
        bytes[(std::size_t) i] = (char) (i % 251);

    return bytes;
}

std::string serverFromArguments()
{
    auto server = std::string {};

    for (const auto& arg: Apps::commandLineArgs())
        if (arg.starts_with("http://") || arg.starts_with("https://"))
            server = arg;

    return std::string {Strings::trimmedView(server, "/")};
}

void request(const HTTP::Request& req,
             std::function<CheckResult(const HTTP::Response&)> judge,
             const Done& done)
{
    HTTP::asyncRequest(
        req,
        [judge = std::move(judge), done](const HTTP::Response& response)
        { done(judge(response)); });
}
} // namespace

struct HelloNetwork
{
    HelloNetwork()
    {
        if (server.empty())
        {
            Console::printError("usage: HelloNetwork <test server URL>, e.g. "
                                "node Tests/Network/Web/TestServer.mjs serve");
            Apps::quit(1);
            return;
        }

        addChecks();
        Console::print(Strings::concat("HelloNetwork on ",
                                       Platform::name(),
                                       " against ",
                                       server,
                                       ", ",
                                       checks.size(),
                                       " checks"));
        checks.start([this](const Vector<std::string>& failed)
                     { finish(failed.empty()); });
    }

    ~HelloNetwork() { HTTP::cancelAllAsyncRequests(); }

    void addChecks()
    {
        checks.add("a blocking call is refused",
                   [this](const Done& d) { checkBlockingIsRefused(d); });
        checks.add("GET", [this](const Done& d) { checkGet(d); });
        checks.add("POST", [this](const Done& d) { checkPost(d); });
        checks.add("404", [this](const Done& d) { checkNotFound(d); });
        checks.add("timeout", [this](const Done& d) { checkTimeout(d); });
        checks.add("followed redirects",
                   [this](const Done& d) { checkFollowedRedirects(d); });
        checks.add("unfollowed redirect",
                   [this](const Done& d) { checkUnfollowedRedirect(d); });
        checks.add("download and read back",
                   [this](const Done& d) { checkDownload(d); });
        checks.add("fetchAsync twice",
                   [this](const Done& d) { checkOnlineResource(d); });
        checks.add("WebSocket echo and close",
                   [this](const Done& d) { checkWebSocket(d); });
    }

    std::string url(const std::string& path) const { return server + path; }

    std::string webSocketUrl(const std::string& path) const
    {
        return "ws" + server.substr(4) + path;
    }

    void finish(bool passed)
    {
        webSocket.reset();
        Console::print(passed ? "PASS" : "FAIL");
        Apps::quit(passed ? 0 : 1);
    }

    void checkBlockingIsRefused(const Done& done) const
    {
        auto response = HTTP::httpRequest(HTTP::Request {url("/get")});
        auto refused = response.statusCode == 0
                       && Strings::contains(response.error, "eacp-core-nested-pump");

        auto fetchRefused = false;

        try
        {
            auto options = OnlineResource::Options {};
            options.info.url = url("/get");
            options.directory = FilePath {"/tmp/eacp-hello-network-blocking"};
            OnlineResource::fetch(options);
        }
        catch (const std::exception& e)
        {
            fetchRefused = Strings::contains(e.what(), "eacp-core-nested-pump");
        }

        done({refused && fetchRefused, response.error});
    }

    void checkGet(const Done& done) const
    {
        request(
            HTTP::Request {url("/get")},
            [](const HTTP::Response& response)
            {
                auto custom =
                    HTTP::findHeaderIgnoringCase(response.headers, "X-Custom");
                auto passed = response.statusCode == 200
                              && response.content.starts_with("hello from ")
                              && custom == "custom-value";
                return CheckResult {passed,
                                    describe(response) + ", X-Custom "
                                        + (custom.empty() ? "hidden" : custom)};
            },
            done);
    }

    void checkPost(const Done& done) const
    {
        auto req = HTTP::Request::post(url("/echo"), "posted-body");
        req.headers["X-Test"] = "abc";
        req.headers["Host"] = "elsewhere.example";
        HTTP::setDefaultUserAgent("HelloNetwork/1.0");

        request(
            req,
            [](const HTTP::Response& response)
            {
                HTTP::setDefaultUserAgent("");
                auto body = response.content;
                auto passed = response.statusCode == 200
                              && Strings::contains(body, R"("method":"POST")")
                              && Strings::contains(body, "posted-body")
                              && Strings::contains(body, R"("x-test":"abc")")
                              && !Strings::contains(body, "elsewhere.example");
                auto agent = Strings::contains(body, "HelloNetwork/1.0")
                                 ? "our User-Agent sent"
                                 : "our User-Agent replaced by the runtime's";
                return CheckResult {passed, describe(response) + ", " + agent};
            },
            done);
    }

    void checkNotFound(const Done& done) const
    {
        request(
            HTTP::Request {url("/status?code=404")},
            [](const HTTP::Response& response)
            {
                return CheckResult {response.statusCode == 404
                                        && response.error.empty(),
                                    describe(response)};
            },
            done);
    }

    void checkTimeout(const Done& done) const
    {
        auto req = HTTP::Request {url("/slow-headers?ms=3000")};
        req.timeout = Time::MS {300};

        request(
            req,
            [](const HTTP::Response& response)
            {
                return CheckResult {response.error == HTTP::timedOutError(),
                                    describe(response)};
            },
            done);
    }

    void checkFollowedRedirects(const Done& done) const
    {
        request(
            HTTP::Request {url("/chain?n=3")},
            [](const HTTP::Response& response)
            {
                return CheckResult {
                    response.statusCode == 200
                        && Strings::contains(response.content, R"("path":"/echo")"),
                    describe(response)};
            },
            done);
    }

    // A browser hides a redirect it is told not to follow; node returns it.
    void checkUnfollowedRedirect(const Done& done) const
    {
        auto req = HTTP::Request {url("/redirect?code=302&to=/get")};
        req.followRedirects = false;

        request(
            req,
            [](const HTTP::Response& response)
            {
                auto hidden = Strings::contains(response.error, "exposes neither");
                auto returned = response.statusCode == 302;
                auto detail = hidden     ? "hidden by the runtime, as a browser does"
                              : returned ? "returned whole, as node does"
                                         : describe(response);
                return CheckResult {hidden || returned, std::string {detail}};
            },
            done);
    }

    void checkDownload(const Done& done) const
    {
        auto download = HTTP::DownloadRequest {
            url(Strings::format("/bytes?size={}", downloadSize)),
            "/tmp/eacp-hello-network-download.bin"};

        HTTP::asyncDownload(
            download,
            [path = download.filePath, done](const HTTP::Response& r)
            {
                auto readBack = Files::readFile(path);
                done({r.statusCode == 200 && readBack == pattern(downloadSize),
                      Strings::format(
                          "{}, {} bytes read back", describe(r), readBack.size())});
            });
    }

    // Twice: the second revalidates with If-None-Match, which a browser
    // preflights, and keeps the copy on the server's 304.
    void checkOnlineResource(const Done& done) const
    {
        auto options = OnlineResource::Options {};
        options.info.url = url("/etag?tag=hello-network&size=5000");
        options.info.fileName = "etag.bin";
        options.directory = FilePath {"/tmp/eacp-hello-network"};

        auto second = [options, done](const OnlineResource::Result& first)
        {
            if (!first.ok || !first.downloaded)
                return done(Gallery::fail("first fetch: " + first.error));

            auto again = options;
            again.onFinished = [done](const OnlineResource::Result& result)
            {
                done({result.ok && !result.downloaded,
                      result.ok
                          ? (result.downloaded ? "downloaded again" : "kept on 304")
                          : result.error});
            };
            OnlineResource::fetchAsync(again);
        };

        auto first = options;
        first.onFinished = second;
        OnlineResource::fetchAsync(first);
    }

    void checkWebSocket(const Done& done)
    {
        auto callbacks = WebSocket::Callbacks {};
        callbacks.onOpen = [this](const std::string&) { webSocket->send("hello"); };
        callbacks.onMessage = [this](const WebSocket::Message& message)
        {
            echoed = message.data;
            webSocket->close(1000, "bye");
        };
        callbacks.onError = [done](const std::string& error)
        { done(Gallery::fail(error)); };
        callbacks.onClose = [this, done](const WebSocket::CloseStatus& status)
        {
            done({echoed == "hello" && status.code == 1000,
                  Strings::format(
                      "echoed \"{}\", closed with {}", echoed, status.code)});
        };

        webSocket.create(webSocketUrl("/ws"), callbacks);
    }

    std::string server = serverFromArguments();
    OwningPointer<WebSocket::Connection> webSocket;
    std::string echoed;
    Gallery::CheckSequence checks {answerLimit};
};

int main(int argc, char* argv[])
{
    return Apps::run<HelloNetwork>(argc, argv);
}
