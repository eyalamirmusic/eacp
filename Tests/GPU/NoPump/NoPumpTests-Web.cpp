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

        auto drawing = RenderPipelineDescriptor {};
        drawing.library = &*state.brokenDrawingLibrary;
        state.refusedDrawing.emplace(device.makeRenderPipeline(drawing));

        auto oversized = TextureDescriptor {};
        oversized.width =
            static_cast<int>(webgpuContext().getLimits().maxTextureDimension2D) + 1;
        oversized.height = 1;
        state.oversizedTexture.emplace(device.makeTexture(oversized));

        auto ordinary = TextureDescriptor {};
        ordinary.width = 4;
        ordinary.height = 4;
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
        auto descriptor = TextureDescriptor {};
        descriptor.width = 4;
        descriptor.height = 4;
        descriptor.format = format;

        check(!Device::shared().makeTexture(descriptor).isValid(),
              "a 16-bit unorm texture is valid without texture-formats-tier1");
    }

    auto target = TextureDescriptor {};
    target.width = 4;
    target.height = 4;
    target.format = TextureFormat::RG11B10Float;
    target.renderTarget = true;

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

    auto descriptor = TextureDescriptor {};
    descriptor.width = 2;
    descriptor.height = 2;
    auto texture = device.makeTexture(descriptor);
    auto pixels = std::array<std::uint8_t, 16> {};
    pixels.fill(0xEE);
    texture.read(pixels.data());

    for (auto byte: pixels)
        check(byte == 0xEE, "a refused Texture::read wrote into dst");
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
