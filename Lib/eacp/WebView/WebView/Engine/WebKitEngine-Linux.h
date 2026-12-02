#pragma once

#include "Protocol.h"

#include <functional>
#include <memory>

namespace eacp::Graphics::WebEngine
{
// What a WebKit engine needs from where it runs that is not a setting.
struct Environment
{
    // WPE: the WPEDisplay* the view is created on. Unused by WebKitGTK,
    // whose view is a widget the helper parents itself.
    void* wpeDisplay = nullptr;
};

using EventSink = std::function<void(Event)>;

// Every WebKit GLib call the WebView makes, behind the protocol's commands
// and events: one web view, its user content manager, its custom schemes,
// policy decisions and downloads. Built against WPE WebKit 2.0 in process,
// and against WebKitGTK 4.1 in the helper (WebKitCompat-Linux.h).
//
// Runs on the thread that owns GLib's default main context, and knows
// nothing of eacp's loop: events go to the sink synchronously, from inside
// whatever WebKit signal produced them, so a sink that reaches app code has
// to defer (InProcessEngine does). This header includes no GLib, so
// the adapters above it don't either.
class WebKitEngine
{
public:
    WebKitEngine(const CreateView& settings,
                 Environment environment,
                 EventSink sink);
    ~WebKitEngine();

    WebKitEngine(const WebKitEngine&) = delete;
    WebKitEngine& operator=(const WebKitEngine&) = delete;

    // False when the view could not be made (no WPE display).
    bool isValid() const;

    // Every command but CreateView, which is the constructor.
    void run(Command command);

    // The WebKitWebView*, for the surface that shows it: WPE's frame host in
    // process, the helper's GtkPlug.
    void* webKitWebView() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl;
};
} // namespace eacp::Graphics::WebEngine
