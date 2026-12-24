#include "Prelude-Web.h"

#include <eacp/Core/Utils/Format.h>
#include <eacp/GPU/GPU.h>
#include <eacp/GPU/WebGPU/WebGPUContext.h>

#include <NanoTest/NanoTest.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>

// The web's GPU without eacp-core-nested-pump, which is how a windowed app is
// linked: nothing here may wait for the GPU, so what needs an answer from it is
// started by a prelude and checked by its case on a later turn. The device is
// requested without the features NoPumpWithheldFeatures-Web.js names, so the
// format cases meet a device that lacks them whatever the adapter has.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace
{
bool hasDevice()
{
    return Device::shared().isValid();
}

WebGPUContext& webgpuContext()
{
    return getWebGPUContext(Device::shared());
}

// A readback of the whole of a Buffer through WebGPU's own mapping, answered on
// a later turn, since Buffer::read cannot wait here.
void readAsynchronously(const Buffer& buffer,
                        std::function<void(const std::uint8_t*)> onRead)
{
    auto& context = webgpuContext();
    const auto& source =
        *static_cast<const WebGPUBufferData*>(buffer.nativeBuffer());
    const auto length = alignTo(source.size, 4);

    auto descriptor = wgpu::BufferDescriptor {};
    descriptor.size = length;
    descriptor.usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst;
    auto staging = context.getDevice().CreateBuffer(&descriptor);

    auto encoder = context.getDevice().CreateCommandEncoder();
    encoder.CopyBufferToBuffer(source.buffer, 0, staging, 0, length);
    auto commands = encoder.Finish();
    context.getQueue().Submit(1, &commands);

    staging.MapAsync(
        wgpu::MapMode::Read,
        0,
        toHostSize(length),
        wgpu::CallbackMode::AllowSpontaneous,
        [staging, length, onRead](wgpu::MapAsyncStatus status, wgpu::StringView)
        {
            if (status != wgpu::MapAsyncStatus::Success)
            {
                onRead(nullptr);
                return;
            }

            onRead(static_cast<const std::uint8_t*>(
                staging.GetConstMappedRange(0, toHostSize(length))));
            staging.Unmap();
        });
}

// Calls `then` once every error scope the device was asked for before this
// call has answered: scopes are answered in the order they were popped.
void afterEarlierScopes(std::function<void()> then)
{
    auto& device = webgpuContext().getDevice();
    device.PushErrorScope(wgpu::ErrorFilter::Validation);
    device.PopErrorScope(
        wgpu::CallbackMode::AllowSpontaneous,
        [then](wgpu::PopErrorScopeStatus, wgpu::ErrorType, wgpu::StringView)
        { then(); });
}

// --- An update off the word grid -------------------------------------------

constexpr auto updateBufferBytes = 16;

struct UnalignedUpdates
{
    std::optional<Buffer> buffer;
    std::array<std::uint8_t, updateBufferBytes> expected {};
    std::array<std::uint8_t, updateBufferBytes> read {};
    bool answered = false;
};

UnalignedUpdates& unalignedUpdates()
{
    static auto state = UnalignedUpdates {};
    return state;
}

// One byte inside a word, three across a word boundary, two ending a word's
// worth short of the end: every byte around them must keep its value.
auto pUnalignedUpdates = NoPump::prelude(
    [](NoPump::Done done)
    {
        if (!hasDevice())
            return done();

        auto& state = unalignedUpdates();

        for (auto i = 0; i < updateBufferBytes; ++i)
            state.expected[(std::size_t) i] = static_cast<std::uint8_t>(0x10 + i);

        state.buffer.emplace(Device::shared().makeBuffer(
            state.expected.data(), updateBufferBytes, BufferUsage::Storage));

        const auto write = [&state](std::int64_t offset, std::int64_t count)
        {
            auto bytes = std::array<std::uint8_t, 4> {};

            for (auto i = 0; i < count; ++i)
                bytes[(std::size_t) i] =
                    static_cast<std::uint8_t>(0xA0 + offset + i);

            state.buffer->update(bytes.data(), count, offset);
            std::memcpy(
                state.expected.data() + offset, bytes.data(), (std::size_t) count);
        };

        write(1, 1);
        write(7, 3);
        write(13, 2);

        readAsynchronously(*state.buffer,
                           [&state, done](const std::uint8_t* bytes)
                           {
                               state.answered = bytes != nullptr;

                               if (bytes != nullptr)
                                   std::memcpy(
                                       state.read.data(), bytes, state.read.size());

                               done();
                           });
    });

// --- Objects WebGPU refuses after eacp has accepted them -------------------

constexpr auto brokenKernel = R"(
@group(0) @binding(0) var<storage, read_write> values: array<f32>;

@compute @workgroup_size(1)
fn main(@builtin(global_invocation_id) id: vec3<u32>)
{
    let wrong: i32 = 1.5;
    values[id.x] = f32(wrong);
}
)";

constexpr auto workingKernel = R"(
@group(0) @binding(0) var<storage, read_write> values: array<f32>;

@compute @workgroup_size(1)
fn main(@builtin(global_invocation_id) id: vec3<u32>)
{
    values[id.x] = 1.0;
}
)";

constexpr auto brokenDrawing = R"(
@vertex
fn vertexMain(@builtin(vertex_index) index: u32) -> @builtin(position) vec4<f32>
{
    return vec4<f32>(f32(index), 0.0, 0.0, 1.0);
}

@fragment
fn fragmentMain() -> @location(0) vec4<f32>
{
    let wrong: u32 = -1.5;
    return vec4<f32>(f32(wrong));
}
)";

struct RefusedObjects
{
    std::optional<ShaderLibrary> brokenKernelLibrary;
    std::optional<ShaderLibrary> workingKernelLibrary;
    std::optional<ShaderLibrary> brokenDrawingLibrary;
    std::optional<ComputePipeline> refusedKernel;
    std::optional<ComputePipeline> acceptedKernel;
    std::optional<RenderPipeline> refusedDrawing;
    std::optional<Texture> oversizedTexture;
    std::optional<Texture> ordinaryTexture;
    bool acceptedAtFirst = false;
    bool answered = false;
};

RefusedObjects& refusedObjects()
{
    static auto state = RefusedObjects {};
    return state;
}

auto pRefusedObjects = NoPump::prelude(
    [](NoPump::Done done)
    {
        if (!hasDevice())
            return done();

        auto& device = Device::shared();
        auto& state = refusedObjects();

        state.brokenKernelLibrary.emplace(device.makeShaderLibrary(
            ShaderSource::wgsl(brokenKernel).withCompute("main")));
        state.workingKernelLibrary.emplace(device.makeShaderLibrary(
            ShaderSource::wgsl(workingKernel).withCompute("main")));
        state.brokenDrawingLibrary.emplace(
            device.makeShaderLibrary(ShaderSource::wgsl(brokenDrawing)
                                         .withVertex("vertexMain")
                                         .withFragment("fragmentMain")));

        state.refusedKernel.emplace(
            device.makeComputePipeline(*state.brokenKernelLibrary));
        state.acceptedKernel.emplace(
            device.makeComputePipeline(*state.workingKernelLibrary));

        auto drawing =
            RenderPipelineDescriptor {.library = &*state.brokenDrawingLibrary};
        state.refusedDrawing.emplace(device.makeRenderPipeline(drawing));

        auto oversized = TextureDescriptor {
            .width =
                static_cast<int>(webgpuContext().getLimits().maxTextureDimension2D)
                + 1,
            .height = 1};
        state.oversizedTexture.emplace(device.makeTexture(oversized));

        auto ordinary = TextureDescriptor {.width = 4, .height = 4};
        state.ordinaryTexture.emplace(device.makeTexture(ordinary));

        state.acceptedAtFirst = state.brokenKernelLibrary->isValid()
                                && state.brokenDrawingLibrary->isValid();

        afterEarlierScopes(
            [&state, done]
            {
                state.answered = true;
                done();
            });
    });

// --- Pipelines requested in an AsyncPipelines::Scope -------------------------

constexpr auto onesKernel = R"(
@group(0) @binding(1) var<storage, read_write> values: array<f32>;

@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) id: vec3<u32>)
{
    values[id.x] = 1.0;
}
)";

constexpr auto onesCount = 64;
using Ones = std::array<float, onesCount>;

struct RequestedPipelines
{
    std::optional<Device> device;
    std::optional<ShaderLibrary> brokenLibrary;
    std::optional<ComputePipeline> broken;
    std::optional<ComputePipeline> brokenRetried;
    std::optional<ComputePipeline> working;
    std::optional<Buffer> inScope;
    std::optional<Buffer> outOfScope;
    Ones writtenInScope {};
    Ones writtenOutOfScope {};
    AsyncPipelines::Stats atFirst;
    AsyncPipelines::Stats afterDrawing;
    AsyncPipelines::Stats atLast;
    bool brokenValidAtFirst = false;
    bool brokenValidInRetry = false;
    int answers = 0;
};

RequestedPipelines& requestedPipelines()
{
    static auto state = RequestedPipelines {};
    return state;
}

void writeOnes(Device& device, const ComputePipeline& pipeline, const Buffer& into)
{
    auto commands = device.makeCommandBuffer();

    {
        auto pass = commands.beginCompute();
        pass.setPipeline(pipeline);
        pass.setOutputBuffer(into, 0);
        pass.dispatch(onesCount);
    }

    commands.commit();
}

void whenNothingIsPending(Device& device, std::function<void()> then)
{
    if (AsyncPipelines::stats(device).pending() == 0)
        return then();

    Threads::callAfter(Time::MS {5},
                       [&device, then] { whenNothingIsPending(device, then); });
}

auto pRequestedPipelines = NoPump::prelude(
    [](NoPump::Done done)
    {
        if (!hasDevice())
            return done();

        auto& state = requestedPipelines();
        auto& device = state.device.emplace();
        state.brokenLibrary.emplace(device.makeShaderLibrary(
            ShaderSource::wgsl(brokenKernel).withCompute("main")));
        const auto workingLibrary = device.makeShaderLibrary(
            ShaderSource::wgsl(onesKernel).withCompute("main"));
        const auto zeroes = Ones {};
        state.inScope.emplace(
            device.makeBuffer(zeroes.data(), sizeof(zeroes), BufferUsage::Storage));
        state.outOfScope.emplace(
            device.makeBuffer(zeroes.data(), sizeof(zeroes), BufferUsage::Storage));

        {
            auto scope = AsyncPipelines::Scope {device};
            state.broken.emplace(device.makeComputePipeline(*state.brokenLibrary));
            state.working.emplace(device.makeComputePipeline(workingLibrary));
            state.brokenValidAtFirst = state.broken->isValid();
            state.atFirst = AsyncPipelines::stats(device);
            writeOnes(device, *state.working, *state.inScope);
        }

        writeOnes(device, *state.working, *state.outOfScope);
        state.afterDrawing = AsyncPipelines::stats(device);

        const auto readInto = [&state, done](const Buffer& buffer, Ones& ones)
        {
            readAsynchronously(buffer,
                               [&state, &ones, done](const std::uint8_t* bytes)
                               {
                                   if (bytes != nullptr)
                                       std::memcpy(ones.data(), bytes, sizeof(ones));

                                   if (++state.answers == 2)
                                       done();
                               });
        };

        whenNothingIsPending(
            device,
            [&state, readInto]
            {
                state.atLast = AsyncPipelines::stats(*state.device);
                state.brokenRetried.emplace(
                    state.device->makeComputePipeline(*state.brokenLibrary));
                state.brokenValidInRetry = state.broken->isValid();
                readInto(*state.inScope, state.writtenInScope);
                readInto(*state.outOfScope, state.writtenOutOfScope);
            });
    });

auto pAbandonedPipeline = NoPump::prelude(
    [](NoPump::Done done)
    {
        if (!hasDevice())
            return done();

        {
            auto device = std::make_optional<Device>();
            auto scope = AsyncPipelines::Scope {*device};
            {
                const auto library = device->makeShaderLibrary(
                    ShaderSource::wgsl(onesKernel).withCompute("main"));
                const auto pipeline = device->makeComputePipeline(library);
            }
            device.reset();
        }

        Threads::callAfter(Time::MS {200}, done);
    });

// Clears to opaque red, for a snapshot that has something to show.
struct RedView final : GPUView
{
    void render(Frame& frame) override
    {
        auto pass = frame.beginPass({Graphics::Color {1.f, 0.f, 0.f, 1.f}});
    }
};
} // namespace

auto tCannotWait = test("NoPump/theSuiteCannotWaitForTheGpu") = []
{
    check(!webgpuCanWait(),
          "GPUNoPumpTests links eacp-core-nested-pump, so it tests nothing");
};

auto tUnalignedUpdate = test("NoPump/anUnalignedUpdateKeepsTheBytesAroundIt") = []
{
    if (!hasDevice())
        return;

    const auto& state = unalignedUpdates();
    check(state.answered, "the readback never answered");

    for (auto i = 0; i < updateBufferBytes; ++i)
        check(state.read[(std::size_t) i] == state.expected[(std::size_t) i],
              Strings::format("byte {} is {}, expected {}",
                              i,
                              state.read[(std::size_t) i],
                              state.expected[(std::size_t) i]));
};

auto tLackedFeatures =
    test("NoPump/aFormatWhoseFeatureTheDeviceLacksMakesNoTexture") = []
{
    if (!hasDevice())
        return;

    auto& context = webgpuContext();

    check(!context.hasFeature(wgpu::FeatureName::TextureFormatsTier1),
          "the device has texture-formats-tier1 though the suite withheld it");
    check(!context.hasFeature(wgpu::FeatureName::RG11B10UfloatRenderable),
          "the device has rg11b10ufloat-renderable though the suite withheld it");

    for (auto format: {TextureFormat::R16Unorm,
                       TextureFormat::RG16Unorm,
                       TextureFormat::RGBA16Unorm})
    {
        auto descriptor =
            TextureDescriptor {.width = 4, .height = 4, .format = format};

        check(!Device::shared().makeTexture(descriptor).isValid(),
              "a 16-bit unorm texture is valid without texture-formats-tier1");
    }

    auto target = TextureDescriptor {.width = 4,
                                     .height = 4,
                                     .format = TextureFormat::RG11B10Float,
                                     .renderTarget = true};

    check(!Device::shared().makeTexture(target).isValid(),
          "an RG11B10 render target is valid without rg11b10ufloat-renderable");

    target.renderTarget = false;
    check(Device::shared().makeTexture(target).isValid(),
          "a sampled RG11B10 texture needs no feature");
};

auto tRefusedObjects =
    test("NoPump/whatTheDeviceRefusedIsInvalidOnceItHasSaidSo") = []
{
    if (!hasDevice())
        return;

    const auto& state = refusedObjects();
    check(state.answered, "the device never answered the error scopes");
    check(state.acceptedAtFirst,
          "the broken libraries were refused up front, which this case does not "
          "test");

    check(!state.refusedKernel->isValid(),
          "a compute pipeline the device refused is still valid");
    check(!state.refusedDrawing->isValid(),
          "a render pipeline the device refused is still valid");
    check(!state.oversizedTexture->isValid(),
          "a texture past the device's size limit is still valid");

    check(state.acceptedKernel->isValid(), "a working kernel lost its pipeline");
    check(state.ordinaryTexture->isValid(), "an ordinary texture became invalid");
};

auto tRequestedPipelines =
    test("NoPump/aPendingPipelineIsSkippedInTheScopeAndBuiltOutsideIt") = []
{
    if (!hasDevice())
        return;

    const auto& state = requestedPipelines();
    check(state.answers == 2, "the readbacks never answered");
    check(state.atFirst.requested == 2 && state.atFirst.pending() == 2);
    check(state.afterDrawing.requested == 2 && state.afterDrawing.ready == 1);

    for (auto value: state.writtenInScope)
        check(value == 0.f, "a pending kernel ran");

    for (auto value: state.writtenOutOfScope)
        check(value == 1.f, "a kernel used outside the scope was skipped");
};

auto tBrokenRequest =
    test("NoPump/aBrokenShaderRequestedInTheScopeCountsAsFailed") = []
{
    if (!hasDevice())
        return;

    const auto& state = requestedPipelines();
    check(state.brokenValidAtFirst);
    check(!state.broken->isValid(), "a refused pipeline is still valid");
    check(state.working->isValid());
    check(state.atLast.ready == 1 && state.atLast.failed == 1);
};

auto tBrokenRetry =
    test("NoPump/aBrokenShaderRetriedOutsideTheScopeStaysRefused") = []
{
    if (!hasDevice())
        return;

    auto& state = requestedPipelines();
    check(state.brokenValidInRetry, "the retry did not reach the earlier object");
    check(!state.brokenRetried->isValid(), "the late refusal was lost");

    const auto again = state.device->makeComputePipeline(*state.brokenLibrary);
    check(!again.isValid(), "a pipeline refused twice was tried again");

    const auto stats = AsyncPipelines::stats(*state.device);
    check(stats.requested == 2 && stats.ready == 1 && stats.failed == 1);
};

auto tReadbackRefused = test("NoPump/theDeviceSaysItCannotReadBack") = []
{
    if (!hasDevice())
        return;

    auto& device = Device::shared();
    check(!device.supportsReadback(),
          "the device claims readback where every read is skipped");

    auto values = std::array<std::uint8_t, 8> {1, 2, 3, 4, 5, 6, 7, 8};
    auto buffer = device.makeBuffer(values.data(), 8, BufferUsage::Storage);
    auto into = std::array<std::uint8_t, 8> {};
    into.fill(0xEE);
    buffer.read(into.data(), 8);

    for (auto byte: into)
        check(byte == 0xEE, "a refused Buffer::read wrote into dst");

    auto descriptor = TextureDescriptor {.width = 2, .height = 2};
    auto texture = device.makeTexture(descriptor);
    auto pixels = std::array<std::uint8_t, 16> {};
    pixels.fill(0xEE);
    texture.read(pixels.data());

    for (auto byte: pixels)
        check(byte == 0xEE, "a refused Texture::read wrote into dst");
};

// --- A device without timestamp-query --------------------------------------

struct UntimedCommands
{
    bool completed = false;
    bool supportsTimings = true;
    int timedPasses = -1;
};

UntimedCommands& untimedCommands()
{
    static auto state = UntimedCommands {};
    return state;
}

auto pUntimedCommands = NoPump::prelude(
    [](NoPump::Done done)
    {
        if (!hasDevice())
            return done();

        auto commands = std::make_shared<CommandBuffer>(Device::shared());

        {
            auto pass = commands->beginCompute("labelled");
        }

        commands->commitAsync().then(
            [commands, done]
            {
                auto& state = untimedCommands();
                state.completed = commands->isComplete();
                state.supportsTimings = commands->supportsPassTimings();
                state.timedPasses = commands->timings().passes.size();
                done();
            });
    });

auto tWithoutTimestamps =
    test("NoPump/aDeviceWithoutTimestampsTimesNothingAndStillDraws") = []
{
    if (!hasDevice())
        return;

    check(!webgpuContext().hasFeature(wgpu::FeatureName::TimestampQuery));

    auto device = Device {};
    auto descriptor =
        TextureDescriptor {.width = 8, .height = 8, .renderTarget = true};
    const auto target = device.makeTexture(descriptor);

    for (auto index = 0; index < 2; ++index)
    {
        auto frame = Frame {device, OffscreenTarget {target.nativeTexture()}};
        auto pass = frame.beginPass({.label = "labelled"});
    }

    check(!device.supportsPassTimings());
    check(device.lastFrameTimings().frameIndex == 0);
    check(device.lastFrameTimings().passes.empty());

    const auto& commands = untimedCommands();
    check(commands.completed);
    check(!commands.supportsTimings);
    check(commands.timedPasses == 0);
};

auto tEmptySnapshot = test("NoPump/aSnapshotThatCannotReadBackIsEmpty") = []
{
    if (!hasDevice())
        return;

    auto view = RedView {};
    view.setBounds({0.f, 0.f, 8.f, 8.f});

    const auto image = static_cast<Graphics::View&>(view).renderNativeContent(1.f);

    check(!image.isValid(),
          "renderNativeContent handed back an image it could not read");
};
