#pragma once

#include "WebView.h"

#include "Engine/Engine.h"

#include <cstdint>
#include <memory>

namespace eacp::Graphics::detail
{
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

    // True to snapshot through takeSnapshot, not the engine's TakeSnapshot.
    virtual bool takesSnapshots() const { return false; }
    virtual void takeSnapshot(WebView::SnapshotCallback callback)
    {
        callback({}, {});
    }
};

// The surface is destroyed before the engine.
struct LinuxWebViewBackend
{
    std::unique_ptr<WebEngine::Engine> engine;
    std::unique_ptr<LinuxWebSurface> surface;
};

// The engine has `onEvent` wired and `settings` sent before this returns.
LinuxWebViewBackend
    makeLinuxWebViewBackend(WebView& owner,
                            const WebEngine::CreateView& settings,
                            std::function<void(WebEngine::Event)> onEvent);

bool isLinuxWebViewRuntimeAvailable();
} // namespace eacp::Graphics::detail
