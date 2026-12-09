#include <Gallery/Demo.h>
#include <eacp/Core/App/Args.h>
#include <eacp/Network/HTTPRpc/RpcClient.h>

#include "schema.client.h"

#include <iostream>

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
        std::cout << "ping -> pong=" << (reply.pong ? "true" : "false")
                  << " serverTimeMs=" << reply.serverTimeMs << "\n";
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << "RPC call failed: " << e.what() << "\n";
        return 1;
    }
}
