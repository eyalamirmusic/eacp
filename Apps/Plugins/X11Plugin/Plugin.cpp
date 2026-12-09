#include "../SpinningTriangle.h"
#include "../X11PluginABI.h"

#include <eacp/Core/Plugins/PluginExport.h>
#include <eacp/Core/Threads/EventLoop-Linux.h>
#include <eacp/Graphics/Window/EmbeddedView.h>

#include <cmath>
#include <memory>

using namespace eacp;

namespace
{
// A background that cycles with the triangle's angle: enough motion that a
// still of the host's window says whether the plugin is being pumped or not.
Graphics::Color washFor(float angle)
{
    auto wash = 0.10f + 0.06f * std::sin(angle * 0.5f);
    return {wash, wash * 0.8f, 0.18f};
}

void logContentSize(const Graphics::View& content)
{
    auto bounds = content.getLocalBounds();
    LOG("X11Plugin: content is now ", (int) bounds.w, "x", (int) bounds.h);
}

// The whole of what a plugin owns: a surface in the host's window, the
// content in it, and the timer that animates it. The timer posts through this
// copy's waker, which is what makes the host's descriptor readable.
struct HostedUI
{
    HostedUI(unsigned long parentWindowId, double scale)
        : view(reinterpret_cast<void*>(parentWindowId))
    {
        // The surface follows the host window until someone calls setBounds on
        // it, so this is what says the parent's ConfigureNotify reached the
        // child.
        content.onResized = [this] { logContentSize(content); };

        view.setPixelsPerPoint((float) scale);
        view.setContentView(content);
    }

    ~HostedUI()
    {
        LOG("X11Plugin: closing after ", content.framesRendered, " frames");
    }

    void advance()
    {
        content.advance();
        content.background = washFor(content.angle);
    }

    PluginDemo::SpinningTriangleView content {washFor(0.f),
                                              0.75f,
                                              {Graphics::Color {1.f, 0.35f, 0.15f},
                                               Graphics::Color {0.15f, 1.f, 0.45f},
                                               Graphics::Color {0.3f, 0.45f, 1.f}}};
    Graphics::EmbeddedView view;
    Threads::Timer timer {[this] { advance(); }, 60};
};

std::unique_ptr<HostedUI> hostedUI;
} // namespace

EACP_PLUGIN_EXPORT int eacp_x11_plugin_open(unsigned long parentWindowId,
                                            double scale)
{
    if (hostedUI != nullptr)
        return 0;

    hostedUI = std::make_unique<HostedUI>(parentWindowId, scale);

    LOG("X11Plugin: opened on window ", parentWindowId, " at scale ", scale);

    return 1;
}

EACP_PLUGIN_EXPORT int eacp_x11_plugin_loop_fd()
{
    return hostedUI != nullptr ? Threads::getEventLoopFd() : -1;
}

EACP_PLUGIN_EXPORT void eacp_x11_plugin_pump()
{
    Threads::pumpEventLoop();
}

EACP_PLUGIN_EXPORT void eacp_x11_plugin_close()
{
    hostedUI.reset();

    // Belt and braces before the host unloads this library: the teardown
    // above leaves nothing deferred that could tick into unmapped code, but
    // anything it did defer runs here rather than never.
    Threads::pumpEventLoop();
}
