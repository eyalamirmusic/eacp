#pragma once

#include "../IPC/Messenger.h"
#include "../Rpc/AsyncCommand.h"

#include <eacp/Core/Utils/Broadcaster.h>

namespace eacp::IPC
{

// Main thread only.
class RpcServer
{
public:
    // bridgeToUse must outlive the server.
    RpcServer(std::string_view name, Miro::Bridge& bridgeToUse);

    RpcServer(const RpcServer&) = delete;
    RpcServer& operator=(const RpcServer&) = delete;
    RpcServer(RpcServer&&) = delete;
    RpcServer& operator=(RpcServer&&) = delete;

    void setCommandExecution(Rpc::CommandExecution mode);

    [[nodiscard]] int connectedClients() const;

    Callback onClientConnected = [] {};
    Callback onClientDisconnected = [] {};

private:
    void serve(Messenger& client);
    void handle(Messenger& client, const std::string& body);
    void broadcast();

    Miro::Bridge& bridge;
    Rpc::CommandExecution commandExecution =
        Rpc::CommandExecution::MainThreadDeferred;
    Vector<Messenger*> clients;
    Listener emitListener;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);

    MessageServer server;
};

OwningPointer<RpcServer> createRPCServer(std::string_view name,
                                         Miro::Bridge& bridgeToUse);

} // namespace eacp::IPC
