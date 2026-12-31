#include "SharedTexturePattern.h"

#include <eacp/Core/Threads/TaskSemaphore.h>
#include <eacp/Core/Utils/Time.h>
#include <eacp/Sprites/SpriteRenderer.h>

#include <atomic>
#include <cstdio>
#include <string>

// The rendering process of SharedTextureTests.
//
//   SharedTextureHarness <address> exit   sends the pattern and exits
//   SharedTextureHarness <address> stay   sends it, prints "sent", waits to be
//                                         killed
using namespace eacp;
using namespace eacp::GPU;
namespace Pattern = SharedTexturePattern;

namespace
{
constexpr auto gpuWait = Time::MS {10000};
constexpr auto longestStay = Time::MS {60000};

void drawPattern(Frame& frame, Sprites::SpriteRenderer& sprites, int index)
{
    sprites.ensure({(float) Pattern::width, (float) Pattern::height}, 1);

    auto pass = frame.beginPass({Pattern::background(index)});
    sprites.begin(pass);
    sprites.fillRect(Pattern::cornerArea(index), Pattern::corner(index));
}

bool renderAndWait(const SharedTexture& first, const SharedTexture& second)
{
    auto completed = Threads::TaskSemaphore {};
    auto succeeded = std::atomic {false};

    auto target = OffscreenTarget {first.texture().nativeTexture()};
    target.waitsForCompletion = false;
    target.onCompleted = [&](bool result)
    {
        succeeded = result;
        completed.signal();
    };

    Sprites::SpriteRenderer sprites[Pattern::count];

    {
        auto frame = Frame {Device::shared(), target};
        drawPattern(frame, sprites[0], 0);

        auto redirect = Frame::Redirect {frame, second.texture(), 1.f};
        drawPattern(frame, sprites[1], 1);
    }

    return completed.waitFor(gpuWait) && succeeded;
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 3)
        return Pattern::harnessFailed;

    auto sender = SharedTextureSender {argv[1]};

    if (!sender.isConnected())
        return Pattern::harnessNotConnected;

    auto& device = Device::shared();
    auto first = SharedTexture {device, Pattern::width, Pattern::height};
    auto second = SharedTexture {device, Pattern::width, Pattern::height};

    if (!first.isValid() || !second.isValid() || !renderAndWait(first, second))
        return Pattern::harnessFailed;

    if (!sender.send(first, {Pattern::generation, 0})
        || !sender.send(second, {Pattern::generation, 1}))
        return Pattern::harnessFailed;

    std::puts("sent");
    std::fflush(stdout);

    if (std::string {argv[2]} == "stay")
        Time::sleep(longestStay);

    return Pattern::harnessSucceeded;
}
