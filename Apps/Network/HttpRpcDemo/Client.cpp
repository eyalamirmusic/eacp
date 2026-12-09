#include <Gallery/Demo.h>
#include <eacp/Core/App/Args.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Network/HTTPRpc/RpcClient.h>

#include "schema.client.h"

namespace HttpRpcClientDemo
{
bool isHttpUrl(std::string_view url)
{
    using eacp::Strings::startsWithCaseInsensitive;
    return startsWithCaseInsensitive(url, "http://")
           || startsWithCaseInsensitive(url, "https://");
}
} // namespace HttpRpcClientDemo

EACP_DEMO(HttpRpcClient)
{
    auto baseUrl = std::string {"http://localhost:8088/rpc"};

    auto cli = eacp::Args::Parser {
        "HttpRpcClient",
        "Calls ping on the HttpRpcServer demo and prints the reply."};
    cli.positional(baseUrl, "URL", "the server's RPC endpoint")
        .check(
            [](const std::string& url) -> std::optional<std::string>
            {
                if (isHttpUrl(url))
                    return std::nullopt;

                return "must start with http:// or https://";
            });

    if (auto code = cli.exitCodeFor(cli.parse(argc, argv)))
        return *code;

    try
    {
        auto rpcClient = eacp::HTTP::Rpc::Client {baseUrl};
        auto client = MiroClient::Client {rpcClient.asInvoker()};

        auto reply = client.ping();
        eacp::Console::print(eacp::Strings::format("ping -> pong={} serverTimeMs={}",
                                                   reply.pong ? "true" : "false",
                                                   reply.serverTimeMs));
        return 0;
    }
    catch (const std::exception& e)
    {
        eacp::Console::printError(
            eacp::Strings::format("RPC call failed: {}", e.what()));
        return 1;
    }
}
