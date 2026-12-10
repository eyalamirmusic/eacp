#include <Gallery/Checks.h>
#include <Gallery/Demo.h>
#include <Miro/Reflect.h>
#include <eacp/Core/App/Args.h>
#include <eacp/Network/Network.h>

// A reflected struct sent as JSON in ten POSTs to an echo server, each answer
// printed: httpbingo.org by default, which sends CORS headers and takes the ten
// at once, or the httpbin-compatible server given as the argument. Exits 1 if
// any request failed.
namespace BasicHttpDemo
{
struct Req
{
    std::string text;

    MIRO_REFLECT(text)
};
} // namespace BasicHttpDemo

EACP_DEMO(BasicHttp)
{
    auto server = std::string {"https://httpbingo.org"};

    auto cli = eacp::Args::Parser {"BasicHttp", "Ten JSON POSTs, echoed back."};
    cli.positional(server, "server", "an httpbin-compatible server");

    if (auto code = cli.exitCodeFor(cli.parse(argc, argv)))
        return *code;

    server = std::string {eacp::Strings::trimmedView(server, "/")};

    auto req = eacp::HTTP::Request(server + "/post");

    req.type = "POST";
    req.headers["Content-Type"] = "application/json";

    auto checks = eacp::Gallery::Checks {};

    for (int index = 0; index < 10; ++index)
    {
        Req r;
        r.text = eacp::Strings::toString(index);
        req.body = Miro::toJSONString(r);
        auto res = req.perform();
        eacp::Console::print(res.content);

        checks.expect(
            res.succeeded(),
            eacp::Strings::format(
                "request {}: status {} {}", index, res.statusCode, res.error));
    }

    return checks.exitCode();
}
