#include "Common.h"

#include <eacp/Core/Utils/Console.h>
#include <eacp/GPU/Windows/D3D12Context.h>

#include <d3d12sdklayers.h>

#include <array>
#include <cstdint>

// TextureDescriptor::clearColor, clearDepth and clearStencil as D3D12's
// optimised clear value. A pass clearing a render target to the value it was
// created with must leave the debug layer silent about it, single-sampled and
// multisampled alike; one clearing to another value still gets that value and
// is what the debug layer is entitled to warn about, which is also the proof
// that the queue being read would have seen a mismatch.
//
// Reads the debug layer's info queue, so it only has something to check in a
// build with the layer on (a Debug build, with Graphics Tools installed); the
// mismatch cases still check the pixels everywhere. Self-skips without a device.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace ClearValueTests
{
namespace
{
constexpr auto targetSize = 4;

struct Mismatches
{
    int color = 0;
    int depth = 0;
};

winrt::com_ptr<ID3D12InfoQueue> infoQueue()
{
    auto queue = winrt::com_ptr<ID3D12InfoQueue>();
    auto* device = getD3D12Context(Device::shared()).getDevice();

    if (device != nullptr)
        device->QueryInterface(__uuidof(ID3D12InfoQueue), queue.put_void());

    return queue;
}

bool isMismatch(D3D12_MESSAGE_ID id)
{
    return id == D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE
           || id == D3D12_MESSAGE_ID_CLEARDEPTHSTENCILVIEW_MISMATCHINGCLEARVALUE;
}

Mismatches takeMismatches(ID3D12InfoQueue& queue)
{
    auto found = Mismatches {};
    const auto stored = queue.GetNumStoredMessages();

    for (auto index = UINT64 {0}; index < stored; ++index)
    {
        auto bytes = SIZE_T {0};

        if (FAILED(queue.GetMessage(index, nullptr, &bytes)))
            continue;

        auto storage = Vector<std::byte> {};
        storage.resize((int) bytes);
        auto* message = reinterpret_cast<D3D12_MESSAGE*>(storage.data());

        if (FAILED(queue.GetMessage(index, message, &bytes))
            || !isMismatch(message->ID))
            continue;

        if (message->ID
            == D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE)
            ++found.color;
        else
            ++found.depth;
    }

    queue.ClearStoredMessages();
    return found;
}

struct ClearResult
{
    std::array<std::uint8_t, 4> firstPixel {};
    Mismatches mismatches;
    bool valid = false;
};

// One pass into a fresh target, which clears and draws nothing, with the
// queue's messages taken around the pass alone - so the drawable's own pass
// after it, which is not what this file is about, cannot be counted.
ClearResult clearTarget(TextureDescriptor descriptor,
                        Graphics::Color clearColor,
                        float clearDepth = 1.f,
                        unsigned char clearStencil = 0)
{
    descriptor.width = targetSize;
    descriptor.height = targetSize;
    descriptor.renderTarget = true;

    auto result = ClearResult {};
    auto texture = Device::shared().makeTexture(descriptor);

    if (!texture.isValid())
        return result;

    auto queue = infoQueue();

    runFrame(
        [&](Frame& frame)
        {
            if (queue)
                queue->ClearStoredMessages();

            {
                auto pass = RenderPassDescriptor {};
                pass.clearColor = clearColor;
                pass.clearDepth = clearDepth;
                pass.clearStencil = clearStencil;
                auto into = frame.beginPass(texture, pass);
            }

            if (queue)
                result.mismatches = takeMismatches(*queue);
        });

    auto bytes = Vector<std::uint8_t> {};
    bytes.resize(targetSize * targetSize * 4);
    texture.read(bytes.data());

    for (auto channel = 0; channel < 4; ++channel)
        result.firstPixel[(std::size_t) channel] = bytes[channel];

    result.valid = true;
    return result;
}

std::array<std::uint8_t, 4> bytesOf(const Graphics::Color& color)
{
    auto toByte = [](float value) { return (std::uint8_t) (value * 255.f + 0.5f); };

    return {toByte(color.r), toByte(color.g), toByte(color.b), toByte(color.a)};
}

bool reportsWhenNoQueue()
{
    if (infoQueue())
        return false;

    Console::print("ClearValueTests: no D3D12 info queue (debug layer off), "
                   "checking pixels only");
    return true;
}

const auto sky = Graphics::Color {0.2f, 0.4f, 0.8f, 1.f};
} // namespace

auto tDefaultBlack = test("ClearValue/aClearToBlackMatchesTheDefault") = []
{
    if (!hasDevice())
        return;

    const auto noQueue = reportsWhenNoQueue();
    const auto result = clearTarget({}, Graphics::Color::black());

    check(result.valid);
    check(result.firstPixel == bytesOf(Graphics::Color::black()));

    if (!noQueue)
        check(result.mismatches.color == 0);
};

auto tMultisampledBlack =
    test("ClearValue/aMultisampledClearToBlackMatchesTheDefault") = []
{
    if (!hasDevice())
        return;

    const auto noQueue = reportsWhenNoQueue();
    const auto result =
        clearTarget({.depth = true, .sampleCount = 4}, Graphics::Color::black());

    check(result.valid);
    check(result.firstPixel == bytesOf(Graphics::Color::black()));

    if (!noQueue)
    {
        check(result.mismatches.color == 0);
        check(result.mismatches.depth == 0);
    }
};

auto tNamedColour = test("ClearValue/aClearToTheNamedColourMatches") = []
{
    if (!hasDevice())
        return;

    const auto noQueue = reportsWhenNoQueue();

    for (auto samples: {1, 4})
    {
        const auto result =
            clearTarget({.clearColor = sky, .sampleCount = samples}, sky);

        check(result.valid);
        check(result.firstPixel == bytesOf(sky));

        if (!noQueue)
            check(result.mismatches.color == 0);
    }
};

auto tNamedDepth = test("ClearValue/aClearToTheNamedDepthAndStencilMatches") = []
{
    if (!hasDevice())
        return;

    const auto noQueue = reportsWhenNoQueue();
    const auto result =
        clearTarget({.stencil = true, .clearDepth = 0.f, .clearStencil = 3},
                    Graphics::Color::black(),
                    0.f,
                    3);

    check(result.valid);

    if (!noQueue)
    {
        check(result.mismatches.color == 0);
        check(result.mismatches.depth == 0);
    }
};

// Still the colour asked for, and the warning this exists to avoid - which is
// what shows the cases above are reading a queue that would have caught one.
auto tOtherColour = test("ClearValue/aClearToAnotherColourStillClearsToIt") = []
{
    if (!hasDevice())
        return;

    const auto noQueue = reportsWhenNoQueue();
    const auto result = clearTarget({}, sky);

    check(result.valid);
    check(result.firstPixel == bytesOf(sky));

    if (!noQueue)
        check(result.mismatches.color > 0);
};
} // namespace ClearValueTests
