#include "DrawableCopy.h"

#include <eacp/Graphics/DComp-Windows.h>
#include <eacp/Graphics/Graphics.h>
#include <eacp/TestSupport/DebugLayerErrors-Windows.h>

// A window resized from inside its GPUView's own frame (a game setting its
// video mode from the frame that reads the setting). The WM_SIZE arrives
// synchronously, so the view hears of the new size while the frame still
// holds a back buffer; the swapchain must keep its buffers until that frame
// is done, then follow the window. In debug builds the D3D12 debug layer is
// on, and whatever it reports at error severity fails the case.

using namespace nano;
using namespace eacp;
using namespace eacp::Graphics;

namespace ResizeInFrameTests
{
using namespace DrawableCopy;

namespace
{
constexpr auto initialSize = 160.f;
constexpr auto resizedSize = 120.f;

const auto teal = Color {0.f, 0.5f, 0.5f, 1.f};

struct Content final : View
{
    Content()
    {
        view.setSampleCount(1);
        addChildren({view});
    }

    void resized() override { view.setBounds(getLocalBounds()); }

    GPU::GPUView view;
};

} // namespace

auto tResizeInFrame =
    test("ResizeInFrame/aWindowResizedInsideItsViewsFrameResizesAfterIt") = []
{
    if (!GPU::Device::shared().isValid() || !isCompositorInitialized())
        return;

    auto& environment = Apps::getAppEnvironment();
    auto previousHeadless = environment.headless;
    environment.headless = false;

    {
        auto options = WindowOptions {.width = (int) initialSize,
                                      .height = (int) initialSize,
                                      .isPrimary = false};

        auto content = Content {};
        auto window = Window {content, options};
        auto& view = content.view;

        // The device is shared, so the queue holds whatever earlier cases left.
        auto queue = debugLayerQueue();
        GPU::getD3D12Context(GPU::Device::shared()).waitIdle();
        takeFirstError(queue.get());

        auto before = Point {};
        auto during = Point {};

        const auto rendered = view.renderFrame(
            [&](GPU::Frame& frame)
            {
                before = frame.pixelSize();
                window.setSize({resizedSize, resizedSize});
                during = frame.pixelSize();
                clear(frame, teal);
            });

        check(rendered);
        check(before.x > 0.f && before.y > 0.f);
        check(during == before);

        GPU::getD3D12Context(GPU::Device::shared()).waitIdle();
        const auto error = takeFirstError(queue.get());
        check(error.empty(), "D3D12 debug layer: " + error);

        auto after = Point {};
        check(view.renderFrame(
            [&](GPU::Frame& frame)
            {
                after = frame.pixelSize();
                clear(frame, teal);
            }));

        const auto bounds = view.getLocalBounds();
        const auto scale = view.backingScale();
        check(after.x == (float) (int) (bounds.w * scale));
        check(after.y == (float) (int) (bounds.h * scale));
        check(after != before);

        GPU::getD3D12Context(GPU::Device::shared()).waitIdle();
        const auto laterError = takeFirstError(queue.get());
        check(laterError.empty(), "D3D12 debug layer: " + laterError);
    }

    environment.headless = previousHeadless;
};
} // namespace ResizeInFrameTests
