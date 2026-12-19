#pragma once

#include "AsyncBridge.h"
#include "ScriptHost.h"

#include <ea_data_structures/Pointers/Broadcaster.h>

#include <atomic>
#include <memory>

namespace eacp::Graphics
{

using EmptyMessage = Miro::EmptyValue;

// Serves a Miro::Bridge's commands and events to a page. See README.md,
// "The bridge".
class WebViewBridge
{
public:
    WebViewBridge(ScriptHost& scriptHostToUse);

    template <typename T>
    WebViewBridge(ScriptHost& scriptHostToUse, T& api)
        : WebViewBridge(scriptHostToUse)
    {
        getBridge().use(api);
    }

    ~WebViewBridge();

    Miro::Bridge& getBridge();

    // Where synchronous handlers run; defaults to MainThreadDeferred.
    void setCommandExecution(CommandExecution mode);
    CommandExecution getCommandExecution() const;

    // Overrides the default for one synchronous command. Call on the main
    // thread, before commands arrive.
    void setCommandExecution(const std::string& command, CommandExecution mode);
    void clearCommandExecution(const std::string& command);

    // Calls a function the page registered with `window.eacp.expose`. Main
    // thread only; rejects if the function throws or is missing.
    Threads::Async<Miro::Json::Value> call(const std::string& functionName,
                                           const Miro::Json::Value& payload);

    Threads::Async<Miro::Json::Value> call(const std::string& functionName);

    template <typename Res, typename Req>
    Threads::Async<Res> call(const std::string& functionName, const Req& request)
    {
        return mapJson<Res>(call(functionName, Miro::toJSON(request)));
    }

    template <typename Res>
    Threads::Async<Res> call(const std::string& functionName)
    {
        return mapJson<Res>(call(functionName, Miro::Json::Value {}));
    }

private:
    void registerBuiltins();
    void onMessage(const std::string& body);
    void deliver(double id,
                 const Miro::Json::Value& result,
                 const std::string* error);
    bool handleCallReply(const Miro::Json::Value& message);
    void broadcast();

    std::shared_ptr<std::atomic<bool>> alive =
        std::make_shared<std::atomic<bool>>(true);

    ScriptHost& scriptHost;
    Miro::Bridge bridge;
    EA::Listener emitListener;
    Vector<OwningPointer<EA::Listener>> stateListeners;
    CommandExecution commandExecution = CommandExecution::MainThreadDeferred;
    std::unordered_map<std::string, CommandExecution> commandModes;

    double callCounter = 0;
    std::unordered_map<double, Threads::AsyncPromise<Miro::Json::Value>>
        pendingCalls;
};

} // namespace eacp::Graphics
