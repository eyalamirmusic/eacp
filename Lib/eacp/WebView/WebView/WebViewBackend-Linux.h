#pragma once

#include "WebView.h"

#include "Engine/Engine.h"

#include <cstdint>
#include <memory>

namespace eacp::Graphics::detail
{
// The half of a Linux WebView backend that is not the engine: how the page
// reaches the screen and the user's focus reaches the page. WPE's is a child
// GPUView fed the frames WebKit renders in process; WebKitGTK's is a
// NativeChildSurface the helper's GtkPlug window embeds into.
class LinuxWebSurface
{
public:
    virtual ~LinuxWebSurface() = default;

    // The WebView's bounds or backing scale changed.
    virtual void resized() = 0;

    virtual void setVisible(bool visible) = 0;
    virtual void setFocused(bool focused) = 0;

    // The engine's ViewCreated: the helper's window to embed, 0 in process.
    virtual void viewCreated(std::int64_t nativeWindow) { (void) nativeWindow; }

    // Whether snapshots come from the surface (what it shows) rather than
    // from the engine's TakeSnapshot.
    virtual bool takesSnapshots() const { return false; }
    virtual void takeSnapshot(WebView::SnapshotCallback callback)
    {
        callback({}, {});
    }
};

// Destroyed surface first, so whatever the surface holds of the engine's view
// goes before the view.
struct LinuxWebViewBackend
{
    std::unique_ptr<WebEngine::Engine> engine;
    std::unique_ptr<LinuxWebSurface> surface;
};

// This build's backend for `owner`, with onEvent wired to `onEvent` and the
// engine sent `settings` before it returns. Defined by the one backend
// source the build compiles: GtkBackend-Linux.cpp or WpeBackend-Linux.cpp, as
// EACP_LINUX_WEBVIEW_BACKEND chose.
LinuxWebViewBackend
    makeLinuxWebViewBackend(WebView& owner,
                            const WebEngine::CreateView& settings,
                            std::function<void(WebEngine::Event)> onEvent);

// Whether this build's backend can run here at all.
bool isLinuxWebViewRuntimeAvailable();
} // namespace eacp::Graphics::detail
