#pragma once

#include "Protocol.h"

#include <functional>
#include <memory>

namespace eacp::Graphics::WebEngine
{
struct Environment
{
    // The WPEDisplay*; unused by WebKitGTK.
    void* wpeDisplay = nullptr;
};

using EventSink = std::function<void(Event)>;

// Runs on the thread that owns GLib's default main context. The sink is
// called synchronously from inside WebKit signals.
class WebKitEngine
{
public:
    WebKitEngine(const CreateView& settings,
                 Environment environment,
                 EventSink sink);
    ~WebKitEngine();

    WebKitEngine(const WebKitEngine&) = delete;
    WebKitEngine& operator=(const WebKitEngine&) = delete;

    bool isValid() const;

    // Every command but CreateView, which is the constructor.
    void run(Command command);

    // The WebKitWebView*.
    void* webKitWebView() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl;
};
} // namespace eacp::Graphics::WebEngine
