#include <Gallery/Demo.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Network/HTTPRpc/RpcClient.h>

#include "schema.client.h"

EACP_DEMO(HttpRpcClient)
{
    auto baseUrl = std::string {"http://localhost:8088/rpc"};
    if (argc > 1)
        baseUrl = argv[1];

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
