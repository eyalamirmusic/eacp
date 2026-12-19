#pragma once

#include "Engine.h"
#include "WebKitEngine-Linux.h"

#include <memory>

namespace eacp::Graphics::WebEngine
{
// Requests sent before a view exists are answered with an error.
class InProcessEngine final : public Engine
{
public:
    explicit InProcessEngine(Environment environment);
    ~InProcessEngine() override;

    InProcessEngine(const InProcessEngine&) = delete;
    InProcessEngine& operator=(const InProcessEngine&) = delete;

    void send(Command command) override;

    // The WebKitWebView*: set once CreateView's send returns, null if it failed.
    void* webKitWebView() const;

private:
    struct State;
    std::shared_ptr<State> state;
};
} // namespace eacp::Graphics::WebEngine
