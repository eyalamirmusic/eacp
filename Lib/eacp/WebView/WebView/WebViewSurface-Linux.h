#pragma once

#include "WpeFrame-Linux.h"

#include <eacp/Core/Utils/Pimpl.h>
#include <eacp/GPU/View/GPUView.h>

#include <array>
#include <cstdint>
#include <functional>
#include <optional>

namespace eacp::Graphics::detail
{
// The drawable's size and its centre pixel as B, G, R, A.
struct PresentedPixels
{
    int width = 0;
    int height = 0;
    std::array<std::uint8_t, 4> centre {};
};

// Ignores the pointer and never takes key focus.
class WebViewSurface final : public GPU::GPUView
{
public:
    explicit WebViewSurface(const WpeFrame& frameToShow);
    ~WebViewSurface() override;

    bool canPresent() const;

    // Call after storing a new frame in the WpeFrame this was made with.
    void frameArrived();

    // Runs on the loop turn after the present, never from inside a render.
    std::function<void()> onPresented = [] {};

    // Counts only frames with new content.
    int presentedFrames() const;

    // For tests; lastPresentedPixels() is empty until a read back completes.
    void readBackNextFrame();
    bool isReadBackPending() const;
    std::optional<PresentedPixels> lastPresentedPixels() const;

    void render(GPU::Frame& frame) override;
    void update(Threads::FrameTime time) override;

private:
    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::Graphics::detail
