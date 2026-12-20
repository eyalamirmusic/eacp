#include <eacp/Core/App/App.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/GPU/Frame/Frame.h>
#include <eacp/GPU/View/GPUView.h>
#include <eacp/Graphics/Window/Window.h>

#include <volk.h>

#include <cstdint>
#include <cstdio>

namespace
{
using namespace eacp;

constexpr auto deadline = Time::MS {2500};

struct CountingView final : GPU::GPUView
{
    void render(GPU::Frame& frame) override
    {
        auto pass = frame.beginPass();
        ++renders;
    }

    int renders = 0;
};

bool repaintAndWait(CountingView& view)
{
    const int before = view.renders;
    view.repaint();
    return Threads::runEventLoopUntil([&] { return view.renders > before; },
                                      deadline);
}

// One borderless window, one view. Only the main thread acquires images.
// Leave every call after the first one to the real driver.
PFN_vkAcquireNextImageKHR acquire = nullptr;
int attempts = 0;

VkResult acquireWithOneTimeout(VkDevice device,
                               VkSwapchainKHR swapchain,
                               std::uint64_t timeout,
                               VkSemaphore semaphore,
                               VkFence fence,
                               std::uint32_t* index)
{
    if (++attempts == 1)
        return VK_TIMEOUT;

    return acquire(device, swapchain, timeout, semaphore, fence, index);
}

int runTest()
{
    if (Apps::getAppEnvironment().headless)
    {
        std::puts("A visible Linux window is required.");
        return 2;
    }

    CountingView view;
    Graphics::Window window {{.title = "Repaint after VK_TIMEOUT",
                              .width = 320,
                              .height = 240,
                              .flags = {Graphics::WindowFlags::Borderless}}};
    window.setContentView(view);
    window.setVisible(true);
    if (!Threads::runEventLoopUntil([&] { return view.renders > 0; }, deadline)
        || !repaintAndWait(view) || !vkAcquireNextImageKHR)
    {
        std::puts("Could not establish a working Vulkan window.");
        return 2;
    }

    // Let startup notifications settle before the only measured repaint.
    Threads::runEventLoopFor(Time::MS {250});
    acquire = vkAcquireNextImageKHR;
    vkAcquireNextImageKHR = acquireWithOneTimeout;
    const bool recovered = repaintAndWait(view);
    vkAcquireNextImageKHR = acquire;

    std::printf("Acquire attempts including the forced timeout: %d\n", attempts);
    if (attempts == 0)
    {
        std::puts("The forced timeout was never reached.");
        return 2;
    }

    if (recovered && attempts > 1)
    {
        std::puts("PASS: the view rendered without another repaint request.");
        return 0;
    }

    if (recovered || attempts > 1 || !repaintAndWait(view))
    {
        std::puts("Inconclusive: check the display and Vulkan driver.");
        return 2;
    }

    std::puts("FAIL: no retry in 2.5 s. A second repaint request rendered.");
    return 1;
}
} // namespace

int main(int argc, char* argv[])
{
    return eacp::Apps::runConsole(argc, argv, runTest);
}
