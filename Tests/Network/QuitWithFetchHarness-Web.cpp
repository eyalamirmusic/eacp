#include <eacp/Core/Core.h>
#include <eacp/Network/Network.h>

#include <tuple>

using namespace eacp;

// The request is answered long after the socket can open even on a loaded
// runner, so it is still in flight when the open quits.
struct QuitWithFetchHarness
{
    QuitWithFetchHarness()
    {
        const auto& args = Apps::commandLineArgs();

        if (args.size() < 2)
        {
            Console::printError("usage: QuitWithFetchHarness <test server URL>");
            Apps::quit(1);
            return;
        }

        const auto& server = args.back();

        HTTP::asyncRequest(HTTP::Request {server + "/slow-headers?ms=10000"},
                           [this](const HTTP::Response&)
                           { fail("the request answered before the quit"); });

        auto callbacks = WebSocket::Callbacks {};
        callbacks.onOpen = [this](const std::string&) { quitWithBothInFlight(); };
        callbacks.onError = [this](const std::string& error)
        { fail(Strings::concat("the socket failed: ", error)); };

        webSocket.create("ws" + server.substr(4) + "/ws", std::move(callbacks));
    }

    void fail(const std::string& reason)
    {
        failed = true;
        Console::printError(Strings::concat("QuitWithFetchHarness: ", reason));
        Apps::quit(1);
    }

    void quitWithBothInFlight()
    {
        if (failed)
            return;

        webSocket->send("echoed after the exit");
        leaveTheSocketOpenAcrossTheExit();
        Apps::quit(0);
    }

    void leaveTheSocketOpenAcrossTheExit() { std::ignore = webSocket.release(); }

    OwningPointer<WebSocket::Connection> webSocket;
    bool failed = false;
};

int main(int argc, char* argv[])
{
    return Apps::run<QuitWithFetchHarness>(argc, argv);
}
