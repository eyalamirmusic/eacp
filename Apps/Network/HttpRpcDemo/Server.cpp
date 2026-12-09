#include "Schema.h"

#include <Gallery/Demo.h>
#include <eacp/Core/App/Args.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Network/HTTPRpc/RpcServer.h>

#include <iostream>

EACP_DEMO(HttpRpcServer)
{
    auto port = std::uint16_t {8088};

    auto cli = eacp::Args::Parser {"HttpRpcServer",
                                   "Serves the ping API over HTTP at /rpc."};
    cli.positional(port, "PORT", "the port to listen on").atLeast(1).atMost(65535);

    if (auto code = cli.exitCodeFor(cli.parse(argc, argv)))
        return *code;

    // Lifetime contract: api declared first → destructed last (after
    // the bridge's listeners and handlers have torn down).
    auto api = Api::PingApi {};
    auto bridge = Miro::Bridge {};
    bridge.use(api);

    auto httpServer = eacp::HTTP::Server {};
    auto rpc = eacp::HTTP::Rpc::Server {httpServer, bridge};

    if (!httpServer.listen(port))
    {
        std::cerr << "Failed to bind RPC server on port " << port << "\n";
        return 1;
    }

    std::cout << "RPC listening on http://localhost:" << port
              << "/rpc (Ctrl-C to quit)\n";

    eacp::Threads::runEventLoop();
    return 0;
}
