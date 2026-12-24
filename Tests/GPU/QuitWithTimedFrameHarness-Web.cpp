#include <eacp/Core/Core.h>
#include <eacp/GPU/GPU.h>

using namespace eacp;
using namespace eacp::GPU;

// The app is destroyed in the turn that exits the runtime, so the frame its
// destructor submits still has its readback pending during static destruction.
// Its target is made at the start, for its validation to have answered by then.
struct QuitWithTimedFrameHarness
{
    QuitWithTimedFrameHarness()
    {
        submitFrame();

        const auto untimed = device.isValid() && !device.supportsPassTimings();
        LOG("QuitWithTimedFrameHarness: ",
            untimed ? "the device times no passes" : device.name());

        Threads::callAfter(Time::MS {100},
                           [untimed] { Apps::quit(untimed ? 1 : 0); });
    }

    ~QuitWithTimedFrameHarness() { submitFrame(); }

    void submitFrame()
    {
        if (!device.isValid())
            return;

        auto frame = Frame {device, OffscreenTarget {target.nativeTexture()}};
        auto pass = frame.beginPass({.label = "timed"});
    }

    Device& device = Device::shared();
    Texture target =
        device.makeTexture({.width = 8, .height = 8, .renderTarget = true});
};

int main()
{
    return Apps::run<QuitWithTimedFrameHarness>();
}
