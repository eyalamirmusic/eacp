#include "Common.h"
#include "SharedTexturePattern.h"

#include <eacp/Core/Process/Process.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Time.h>

#include <optional>
#include <vector>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace SharedTextureTests
{
namespace
{
namespace Pattern = SharedTexturePattern;

constexpr auto testWait = Time::MS {15000};
constexpr auto promptly = Time::MS {1000};

bool canShareTextures()
{
    return hasDevice() && SharedTextureReceiver::isSupported();
}

struct Received
{
    SharedTexture texture;
    SharedTextureTag tag;
};

struct Inbox
{
    bool waitFor(std::size_t count)
    {
        return Threads::runEventLoopUntil([&] { return received.size() >= count; },
                                          testWait);
    }

    std::vector<Received> received;

    SharedTextureReceiver receiver {
        Device::shared(),
        [this](SharedTexture texture, const SharedTextureTag& tag)
        { received.push_back({std::move(texture), tag}); }};
};

Processes::Process startHarness(const std::string& address, const std::string& mode)
{
    return Processes::Process {EACP_SHARED_TEXTURE_HARNESS, {address, mode}};
}

bool holdsPattern(const Inbox& inbox)
{
    if (inbox.received.size() != Pattern::count)
        return false;

    for (auto index = 0; index < Pattern::count; ++index)
    {
        const auto& [texture, tag] = inbox.received[(std::size_t) index];

        if (tag != SharedTextureTag {Pattern::generation, index}
            || !Pattern::holds(texture.texture(), index))
            return false;
    }

    return true;
}
} // namespace

auto tUnsupported = test("SharedTexture/isInvalidWhereUnsupported") = []
{
    if (!hasDevice() || SharedTexture::isSupported())
        return;

    auto receiver = SharedTextureReceiver {
        Device::shared(), [](SharedTexture, const SharedTextureTag&) {}};

    check(!(SharedTexture {Device::shared(), 4, 4}.isValid()));
    check(!receiver.isValid());
    check(receiver.address().empty());
    check(!SharedTextureSender {"nobody"}.isConnected());
};

auto tDrawsAndReads = test("SharedTexture/isARenderTargetOfItsSize") = []
{
    if (!canShareTextures())
        return;

    auto& device = Device::shared();
    const auto shared = SharedTexture {device, 13, 7};

    check(shared.isValid());
    check(shared.width() == 13 && shared.height() == 7);
    check(shared.texture().isRenderTarget());
    check(shared.texture().format() == TextureFormat::BGRA8Unorm);

    const auto mapped = SharedTexture {device, shared.nativeMemory()};
    const auto color = Graphics::Color {0.25f, 0.5f, 0.75f, 1.f};

    runBareFrame([&](Frame& frame) { frame.beginPass(shared.texture(), {color}); });

    check(textureHolds(mapped.texture(), color), "both map the same memory");
};

auto tRefusesSizes = test("SharedTexture/refusesASizeNoTextureHas") = []
{
    if (!canShareTextures())
        return;

    auto& device = Device::shared();

    check(!(SharedTexture {device, 0, 4}.isValid()));
    check(!(SharedTexture {device, 4, -1}.isValid()));
    check(!(SharedTexture {device, 1 << 20, 4}.isValid()));
    check(!(SharedTexture {device, nullptr}.isValid()));
};

auto tCrossesProcesses =
    test("SharedTexture/theParentReadsWhatTheChildRendered") = []
{
    if (!canShareTextures())
        return;

    auto inbox = Inbox {};
    check(inbox.receiver.isValid());

    auto child = startHarness(inbox.receiver.address(), "exit");
    inbox.receiver.acceptFrom(child.id());

    check(inbox.waitFor(Pattern::count));
    check(holdsPattern(inbox));
    check(child.wait() == Pattern::harnessSucceeded);
};

auto tOutlivesTheChild =
    test("SharedTexture/staysReadableAfterTheChildIsKilled") = []
{
    if (!canShareTextures())
        return;

    auto inbox = std::optional<Inbox> {std::in_place};
    auto child = startHarness(inbox->receiver.address(), "stay");
    inbox->receiver.acceptFrom(child.id());

    check(inbox->waitFor(Pattern::count));
    check(child.isRunning());

    child.kill();
    child.wait();

    check(holdsPattern(*inbox));

    const auto deadline = Time::Deadline {promptly};
    inbox.reset();
    check(!deadline.expired(), "a dead child does not hold up the receiver");
};

// The harness's textures are queued ahead of the accepted ones, so they were
// judged by the time those arrive.
auto tRejectsStrangers = test("SharedTexture/dropsWhatAnotherProcessSends") = []
{
    if (!canShareTextures())
        return;

    auto inbox = Inbox {};
    auto stranger = startHarness(inbox.receiver.address(), "exit");
    check(stranger.wait() == Pattern::harnessSucceeded, "its sends went through");

    auto expected = startHarness(inbox.receiver.address(), "exit");
    inbox.receiver.acceptFrom(expected.id());

    check(inbox.waitFor(Pattern::count));
    check(expected.wait() == Pattern::harnessSucceeded);
    Threads::runEventLoopFor(Time::MS {50});

    check(holdsPattern(inbox), "one process's two textures, not four");
};

auto tDropsEveryStranger = test("SharedTexture/deliversNothingFromAStranger") = []
{
    if (!canShareTextures())
        return;

    auto inbox = Inbox {};
    auto expected = startHarness("eacp.tests.nobody", "exit");
    inbox.receiver.acceptFrom(expected.id());

    auto stranger = startHarness(inbox.receiver.address(), "exit");
    check(stranger.wait() == Pattern::harnessSucceeded);
    check(expected.wait() == Pattern::harnessNotConnected);

    Threads::runEventLoopFor(Time::MS {200});
    check(inbox.received.empty());
};

auto tNobodyConnects = test("SharedTexture/destroysPromptlyWithNoChild") = []
{
    if (!canShareTextures())
        return;

    const auto deadline = Time::Deadline {promptly};

    {
        auto neverStarted = Inbox {};
        auto listening = Inbox {};
        listening.receiver.acceptFrom(1);
        Time::sleep(Time::MS {20});
    }

    check(!deadline.expired());
};

auto tReceiverGone = test("SharedTexture/sendFailsOnceTheReceiverIsGone") = []
{
    if (!canShareTextures())
        return;

    auto inbox = std::optional<Inbox> {std::in_place};
    const auto address = inbox->receiver.address();
    const auto texture = SharedTexture {Device::shared(), 4, 4};
    auto sender = SharedTextureSender {address};

    check(sender.isConnected());

    inbox.reset();

    check(!sender.send(texture, {}, promptly));
    check(!SharedTextureSender {address}.isConnected());
};

auto tFullQueue = test("SharedTexture/sendTimesOutOnAFullQueue") = []
{
    if (!canShareTextures())
        return;

    auto inbox = Inbox {};
    const auto texture = SharedTexture {Device::shared(), 4, 4};
    auto sender = SharedTextureSender {inbox.receiver.address()};
    auto queued = 0;

    while (queued < 10000 && sender.send(texture, {}, Time::MS {10}))
        ++queued;

    check(queued > 0 && queued < 10000);
};
} // namespace SharedTextureTests
