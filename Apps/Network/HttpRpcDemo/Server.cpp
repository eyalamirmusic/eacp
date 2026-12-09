#include "Schema.h"

#include <Gallery/Demo.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Network/HTTPRpc/RpcServer.h>

#include <cstdlib>

EACP_DEMO(HttpRpcServer)
{
    auto port = 8088;
    if (argc > 1)
        port = std::atoi(argv[1]);

    // Lifetime contract: api declared first → destructed last (after
    // the bridge's listeners and handlers have torn down).
    auto api = Api::PingApi {};
    auto bridge = Miro::Bridge {};
    bridge.use(api);

    auto httpServer = eacp::HTTP::Server {};
    auto rpc = eacp::HTTP::Rpc::Server {httpServer, bridge};

    if (!httpServer.listen(port))
    {
        eacp::Console::printError(
            eacp::Strings::format("Failed to bind RPC server on port {}", port));
        return 1;
    }

    eacp::Console::print(eacp::Strings::format(
        "RPC listening on http://localhost:{}/rpc (Ctrl-C to quit)", port));

    eacp::Threads::runEventLoop();
    return 0;
}
