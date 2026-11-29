#pragma once

#include "Engine.h"
#include "WebKitEngine-Linux.h"

#include <memory>

namespace eacp::Graphics::WebEngine
{
// The engine in this process: a WebKitEngine run on eacp's own main thread,
// with GLib's default context pumped from eacp's loop. The WPE backend uses
// it.
//
// CreateView makes the WebKitEngine, so webKitWebView() answers as soon as
// that send returns. Events are delivered on a later loop turn, one each, in
// the order WebKit produced them, never from inside a WebKit signal. Until a
// view exists, requests that expect an answer are answered with an error.
class InProcessEngine final : public Engine
{
public:
    explicit InProcessEngine(Environment environment);
    ~InProcessEngine() override;

    InProcessEngine(const InProcessEngine&) = delete;
    InProcessEngine& operator=(const InProcessEngine&) = delete;

    void send(Command command) override;

    // The WebKitWebView*, or null before CreateView or when it failed.
    void* webKitWebView() const;

private:
    struct State;
    std::shared_ptr<State> state;
};
} // namespace eacp::Graphics::WebEngine
