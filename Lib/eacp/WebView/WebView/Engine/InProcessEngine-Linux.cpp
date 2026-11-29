#include "InProcessEngine-Linux.h"

#include "../GLibPump-Linux.h"

#include <eacp/Core/Threads/EventLoop.h>

#include <utility>

namespace eacp::Graphics::WebEngine
{
struct InProcessEngine::State : std::enable_shared_from_this<State>
{
    static constexpr auto notInitialized = "WebView not initialized";

    State(InProcessEngine& ownerToUse, Environment environmentToUse)
        : owner(ownerToUse)
        , environment(environmentToUse)
    {
    }

    void send(Command command)
    {
        if (auto* settings = std::get_if<CreateView>(&command))
        {
            create(*settings);
            return;
        }

        if (core != nullptr)
        {
            core->run(std::move(command));
            return;
        }

        answerWithoutView(command);
    }

    void create(const CreateView& settings)
    {
        if (core != nullptr)
            return;

        detail::ensureGLibPump();

        core = std::make_unique<WebKitEngine>(settings,
                                              environment,
                                              [this](Event event)
                                              { deliverLater(std::move(event)); });

        if (core->isValid())
        {
            deliverLater(ViewCreated {});
            return;
        }

        core.reset();
        deliverLater(ViewFailed {"WebKit could not create a web view"});
    }

    void answerWithoutView(const Command& command)
    {
        if (auto* script = std::get_if<EvaluateScript>(&command))
        {
            if (script->id != 0)
                deliverLater(ScriptResult {script->id, {}, notInitialized});
        }
        else if (auto* snapshot = std::get_if<TakeSnapshot>(&command))
        {
            deliverLater(SnapshotResult {snapshot->id, notInitialized, {}});
        }
    }

    // WebKit signals run inside GLib's dispatch, where app code that destroys
    // the view would pull the WebKitWebView out from under its own signal.
    void deliverLater(Event event)
    {
        Threads::callAsync(
            [weak = weak_from_this(), event = std::move(event)]
            {
                if (auto alive = weak.lock())
                    alive->owner.onEvent(event);
            });
    }

    InProcessEngine& owner;
    Environment environment;
    std::unique_ptr<WebKitEngine> core;
};

InProcessEngine::InProcessEngine(Environment environment)
    : state(std::make_shared<State>(*this, environment))
{
}

InProcessEngine::~InProcessEngine() = default;

void InProcessEngine::send(Command command)
{
    state->send(std::move(command));
}

void* InProcessEngine::webKitWebView() const
{
    return state->core != nullptr ? state->core->webKitWebView() : nullptr;
}
} // namespace eacp::Graphics::WebEngine
