#include "Common.h"

#include <emscripten/emscripten.h>

#include <optional>

// The device's pipeline cache and AsyncPipelines::Scope on WebGPU: what counts
// as one pipeline, what a pending one draws in a scope and out of one, and
// what is left when its owners go first. Each case names its shaders, so that
// none finds another's pipelines in the shared device's cache.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace AsyncPipelineTestsWeb
{
namespace
{
constexpr auto targetSize = 8;
constexpr auto pixelCount = targetSize * targetSize;
constexpr auto valueCount = 64;

constexpr auto greenTriangle = R"(
@id(0) override level: f32 = 1.0;

@vertex
fn vertexMain(@builtin(vertex_index) index: u32) -> @builtin(position) vec4<f32>
{
    let x = f32(index & 1u) * 4.0 - 1.0;
    let y = f32(index >> 1u) * 4.0 - 1.0;
    return vec4<f32>(x, y, 0.5, 1.0);
}

@fragment
fn fragmentMain() -> @location(0) vec4<f32>
{
    return vec4<f32>(0.0, level, 0.0, 1.0);
}
)";

constexpr auto sampledTriangle = R"(
@group(0) @binding(17) var image: texture_2d<f32>;
@group(0) @binding(33) var imageSampler: sampler;

@vertex
fn vertexMain(@builtin(vertex_index) index: u32) -> @builtin(position) vec4<f32>
{
    let x = f32(index & 1u) * 4.0 - 1.0;
    let y = f32(index >> 1u) * 4.0 - 1.0;
    return vec4<f32>(x, y, 0.5, 1.0);
}

@fragment
fn fragmentMain() -> @location(0) vec4<f32>
{
    let red = textureSampleLevel(image, imageSampler, vec2<f32>(0.5), 0.0).r;
    return vec4<f32>(0.0, red, 0.0, 1.0);
}
)";

constexpr auto onesKernel = R"(
@group(0) @binding(1) var<storage, read_write> values: array<f32>;

@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) id: vec3<u32>)
{
    values[id.x] = 1.0;
}
)";

constexpr auto imageKernel = R"(
@group(0) @binding(17) var image: texture_storage_2d<rgba8unorm, write>;

@compute @workgroup_size(8, 8)
fn main(@builtin(global_invocation_id) id: vec3<u32>)
{
    textureStore(image, id.xy, vec4<f32>(1.0));
}
)";

std::string named(std::string_view name, std::string_view wgsl)
{
    return "// " + std::string {name} + "\n" + std::string {wgsl};
}

ShaderLibrary drawingLibrary(Device& device,
                             std::string_view name,
                             std::string_view wgsl = greenTriangle)
{
    return device.makeShaderLibrary(ShaderSource::wgsl(named(name, wgsl))
                                        .withVertex("vertexMain")
                                        .withFragment("fragmentMain"));
}

ShaderLibrary kernelLibrary(Device& device,
                            std::string_view name,
                            std::string_view wgsl = onesKernel)
{
    return device.makeShaderLibrary(
        ShaderSource::wgsl(named(name, wgsl)).withCompute("main"));
}

int requested(Device& device)
{
    return AsyncPipelines::stats(device).requested;
}

void settle(Device& device)
{
    const auto settled = Threads::runEventLoopUntil(
        [&] { return AsyncPipelines::stats(device).pending() == 0; },
        Time::MS {10000});
    check(settled, "a pipeline is still pending");
}

int greenPixels(const FrameDraw& draw)
{
    const auto image = runBareFrame(draw, (float) targetSize);
    check(image.isValid());
    return countPixels(image, isGreen);
}

int greenPixels(const RenderPipeline& pipeline)
{
    return greenPixels(
        [&](Frame& frame)
        {
            auto pass = frame.beginPass({Graphics::Color {1.f, 0.f, 0.f, 1.f}});
            pass.setPipeline(pipeline);
            pass.draw(3);
        });
}

float sumOfOnes(Device& device, const ComputePipeline& pipeline)
{
    auto values = Vector<float> {};
    values.resize(valueCount);
    auto buffer = device.makeBuffer(values);

    auto commands = device.makeCommandBuffer();

    {
        auto pass = commands.beginCompute();
        pass.setPipeline(pipeline);
        pass.setOutputBuffer(buffer, 0);
        pass.dispatch(valueCount);
    }

    commands.commit();
    buffer.read(values.data(), buffer.size());

    auto sum = 0.f;

    for (auto value: values)
        sum += value;

    return sum;
}

bool filtersFloat32()
{
    return EM_ASM_INT({
               const device = Module['preinitializedWebGPUDevice'];
               return device.features.has('float32-filterable') ? 1 : 0;
           })
           != 0;
}

void setDeviceLost(bool lost)
{
    EM_ASM({ Module['eacpWebGPUDeviceLost'] = $0 != 0; }, lost ? 1 : 0);
}

// While one lives, counts what the browser is asked to build, and refuses the
// background builds if told to.
class WatchedBuilds
{
public:
    explicit WatchedBuilds(bool refuseInBackground)
    {
        EM_ASM({
            Module['eacpTestBuildsOnTheSpot'] = 0;
            Module['eacpTestBuildsInBackground'] = 0;
        });
        watch("createRenderPipeline", refuseInBackground);
        watch("createComputePipeline", refuseInBackground);
    }

    ~WatchedBuilds()
    {
        unwatch("createRenderPipeline");
        unwatch("createComputePipeline");
    }

    WatchedBuilds(const WatchedBuilds&) = delete;
    WatchedBuilds& operator=(const WatchedBuilds&) = delete;

    int onTheSpot() const
    {
        return EM_ASM_INT({ return Module['eacpTestBuildsOnTheSpot']; });
    }

    int inBackground() const
    {
        return EM_ASM_INT({ return Module['eacpTestBuildsInBackground']; });
    }

private:
    static void watch(const char* method, bool refuseInBackground)
    {
        EM_ASM(
            {
                const device = Module['preinitializedWebGPUDevice'];
                const original = Object.getPrototypeOf(device);
                const now = UTF8ToString($0);
                const later = now + 'Async';
                const refuse = $1 != 0;

                device[now] = (descriptor) =>
                {
                    ++Module['eacpTestBuildsOnTheSpot'];
                    return original[now].call(device, descriptor);
                };
                device[later] = (descriptor) =>
                {
                    ++Module['eacpTestBuildsInBackground'];
                    return refuse ? Promise.reject(new Error('a test refusal'))
                                  : original[later].call(device, descriptor);
                };
            },
            method,
            refuseInBackground ? 1 : 0);
    }

    static void unwatch(const char* method)
    {
        EM_ASM(
            {
                const device = Module['preinitializedWebGPUDevice'];
                delete device[UTF8ToString($0)];
                delete device[UTF8ToString($0) + 'Async'];
            },
            method);
    }
};

bool counts(Device& device, int ready, int failed)
{
    const auto stats = AsyncPipelines::stats(device);
    return stats.ready == ready && stats.failed == failed && stats.pending() == 0;
}
} // namespace

auto tDraw = test("AsyncPipelinesWeb/aPendingDrawIsSkippedAndALaterOneDraws") = []
{
    if (!hasDevice())
        return;

    auto& device = Device::shared();
    const auto library = drawingLibrary(device, "pending draw");
    const auto descriptor = RenderPipelineDescriptor {.library = &library};

    {
        auto scope = AsyncPipelines::Scope {device};

        // Requested inside the frame, whose setup may wait long enough for the
        // answer to arrive.
        const auto drawn = greenPixels(
            [&](Frame& frame)
            {
                const auto throwaway = device.makeRenderPipeline(descriptor);
                check(throwaway.isValid(), "a pending pipeline is not valid");

                auto pass = frame.beginPass({Graphics::Color {1.f, 0.f, 0.f, 1.f}});
                pass.setPipeline(throwaway);
                pass.draw(3);
            });

        check(drawn == 0);
    }

    settle(device);
    const auto before = requested(device);
    const auto pipeline = device.makeRenderPipeline(descriptor);

    check(greenPixels(pipeline) == pixelCount);
    check(requested(device) == before);
};

auto tDispatch =
    test("AsyncPipelinesWeb/aPendingDispatchIsSkippedAndALaterOneRuns") = []
{
    if (!hasDevice())
        return;

    auto device = Device {};
    const auto library = kernelLibrary(device, "pending dispatch");

    {
        auto scope = AsyncPipelines::Scope {device};
        const auto throwaway = device.makeComputePipeline(library);

        check(throwaway.isValid(), "a pending pipeline is not valid");
        check(sumOfOnes(device, throwaway) == 0.f);
        settle(device);
        check(sumOfOnes(device, throwaway) == (float) valueCount);
    }

    const auto pipeline = device.makeComputePipeline(library);
    check(sumOfOnes(device, pipeline) == (float) valueCount);
    check(requested(device) == 1);
};

auto tSharing = test("AsyncPipelinesWeb/onlyADifferingPipelineIsRequested") = []
{
    if (!hasDevice())
        return;

    auto device = Device {};
    auto scope = AsyncPipelines::Scope {device};

    const auto library = drawingLibrary(device, "sharing");
    const auto sameSource = drawingLibrary(device, "sharing");
    const auto otherSource = drawingLibrary(device, "sharing, but not this");

    auto descriptor = RenderPipelineDescriptor {.library = &library};
    const auto first = device.makeRenderPipeline(descriptor);
    check(requested(device) == 1);

    descriptor.library = &sameSource;
    const auto second = device.makeRenderPipeline(descriptor);
    check(requested(device) == 1, "an identical pipeline was requested again");

    const auto expectNew = [&](const char* what, const auto& change)
    {
        auto changed = descriptor;
        change(changed);

        const auto before = requested(device);
        const auto pipeline = device.makeRenderPipeline(changed);
        check(requested(device) == before + 1, what);

        const auto again = device.makeRenderPipeline(changed);
        check(requested(device) == before + 1, what);
    };

    expectNew("source", [&](auto& d) { d.library = &otherSource; });
    expectNew("format", [](auto& d) { d.colorFormat = PixelFormat::RGBA8Unorm; });
    expectNew("blend", [](auto& d) { d.blendMode = BlendMode::Additive; });
    expectNew("write mask", [](auto& d) { d.colorWriteMask.red = false; });
    expectNew("culling", [](auto& d) { d.cullMode = CullMode::Back; });
    expectNew("topology", [](auto& d) { d.topology = PrimitiveTopology::Lines; });
    expectNew("samples", [](auto& d) { d.sampleCount = 4; });
    expectNew("depth", [](auto& d) { d.depth = true; });
    expectNew("depth bias",
              [](auto& d)
              {
                  d.depth = true;
                  d.depthBias.slopeScale = 2.f;
              });
    expectNew("vertex layout",
              [](auto& d)
              {
                  d.vertexLayout.attribute(VertexFormat::Float2, 0);
                  d.vertexLayout.stride = sizeof(float) * 2;
              });
    expectNew("constants",
              [](auto& d) { d.constants.set(PipelineConstant::ofFloat(0, 0.5f)); });
};

auto tDepthVariant =
    test("AsyncPipelinesWeb/aDepthFormatVariantIsPendingOnceThenDraws") = []
{
    if (!hasDevice())
        return;

    auto& device = Device::shared();
    const auto library = drawingLibrary(device, "depth variant");
    const auto pipeline = device.makeRenderPipeline(
        {.library = &library, .colorFormat = PixelFormat::RGBA8Unorm});
    const auto target = device.makeTexture({.width = targetSize,
                                            .height = targetSize,
                                            .renderTarget = true,
                                            .depth = true});
    const auto before = requested(device);

    const auto drawIntoTarget = [&]
    {
        runFrame(
            [&](Frame& frame)
            {
                auto pass = frame.beginPass(target, {Graphics::Color::black()});
                pass.setPipeline(pipeline);
                pass.draw(3);
            });
    };

    {
        auto scope = AsyncPipelines::Scope {device};
        drawIntoTarget();
        check(textureHolds(target, Graphics::Color::black()));
        drawIntoTarget();
        check(requested(device) == before + 1);
    }

    settle(device);
    drawIntoTarget();
    check(requested(device) == before + 1);
    check(textureHolds(target, {0.f, 1.f, 0.f, 1.f}));
};

auto tStripVariant =
    test("AsyncPipelinesWeb/aStripIndexVariantIsPendingOnceThenDraws") = []
{
    if (!hasDevice())
        return;

    auto& device = Device::shared();
    const auto library = drawingLibrary(device, "strip variant");
    const auto pipeline = device.makeRenderPipeline(
        {.library = &library, .topology = PrimitiveTopology::TriangleStrip});
    const std::uint32_t corners[] = {0, 1, 2};
    const auto indices = device.makeBuffer(corners, BufferUsage::Index);
    const auto before = requested(device);

    const auto draw = [&](Frame& frame)
    {
        auto pass = frame.beginPass({Graphics::Color {1.f, 0.f, 0.f, 1.f}});
        pass.setPipeline(pipeline);
        pass.drawIndexed(indices, 3, IndexFormat::UInt32);
    };

    {
        auto scope = AsyncPipelines::Scope {device};
        check(greenPixels(draw) == 0);
    }

    check(requested(device) == before + 1);
    check(greenPixels(draw) == pixelCount);
    check(requested(device) == before + 1);
};

auto tUnfilterableVariant =
    test("AsyncPipelinesWeb/anUnfilterableTextureVariantIsPendingOnceThenDraws") = []
{
    if (!hasDevice())
        return;

    auto& device = Device::shared();
    const auto library = drawingLibrary(device, "unfilterable", sampledTriangle);
    const auto pipeline = device.makeRenderPipeline({.library = &library});
    const auto one = 1.f;
    const auto texture = device.makeTexture(
        {.width = 1, .height = 1, .format = TextureFormat::R32Float}, &one);
    const auto filterable = filtersFloat32();
    const auto before = requested(device);

    const auto draw = [&](Frame& frame)
    {
        auto pass = frame.beginPass({Graphics::Color {1.f, 0.f, 0.f, 1.f}});
        pass.setPipeline(pipeline);
        pass.setFragmentTexture(texture, 0);
        pass.draw(3);
    };

    {
        auto scope = AsyncPipelines::Scope {device};
        check(greenPixels(draw) == (filterable ? pixelCount : 0));
    }

    settle(device);
    check(greenPixels(draw) == pixelCount);
    check(requested(device) == before + (filterable ? 0 : 1));
};

auto tStorageVariant =
    test("AsyncPipelinesWeb/aStorageFormatVariantIsPendingOnceThenRuns") = []
{
    if (!hasDevice())
        return;

    auto device = Device {};
    const auto library = kernelLibrary(device, "storage variant", imageKernel);
    const auto pipeline = device.makeComputePipeline(library);
    const auto image = device.makeTexture({.width = targetSize,
                                           .height = targetSize,
                                           .format = TextureFormat::R32Float,
                                           .computeWrite = true});
    check(requested(device) == 1);

    const auto sumAfterDispatch = [&]
    {
        auto commands = device.makeCommandBuffer();

        {
            auto pass = commands.beginCompute();
            pass.setPipeline(pipeline);
            pass.setOutputTexture(image, 0);
            pass.dispatch(targetSize, targetSize);
        }

        commands.commit();

        float texels[pixelCount] = {};
        image.read(texels);

        auto sum = 0.f;

        for (auto texel: texels)
            sum += texel;

        return sum;
    };

    {
        auto scope = AsyncPipelines::Scope {device};
        check(sumAfterDispatch() == 0.f);
        check(requested(device) == 2);
    }

    settle(device);
    check(sumAfterDispatch() == (float) pixelCount);
    check(requested(device) == 2);
};

auto tPendingOutside =
    test("AsyncPipelinesWeb/aPendingPipelineDrawsAtOnceOutsideTheScope") = []
{
    if (!hasDevice())
        return;

    auto& device = Device::shared();
    const auto library = drawingLibrary(device, "pending outside");
    const auto kernels = kernelLibrary(device, "pending outside");
    auto scope = std::make_optional<AsyncPipelines::Scope>(device);
    const auto pipeline = device.makeRenderPipeline({.library = &library});
    const auto kernel = device.makeComputePipeline(kernels);
    const auto during = AsyncPipelines::stats(device);
    scope.reset();

    check(during.pending() == 2);
    check(greenPixels(pipeline) == pixelCount);
    check(sumOfOnes(device, kernel) == (float) valueCount);
    check(requested(device) == during.requested);
    check(AsyncPipelines::stats(device).pending() == 0);
};

auto tScopeEndsMidPass =
    test("AsyncPipelinesWeb/aPipelineSetInTheScopeAndDrawnAfterItDraws") = []
{
    if (!hasDevice())
        return;

    auto& device = Device::shared();
    const auto library = drawingLibrary(device, "scope ends mid pass");

    const auto drawn = greenPixels(
        [&](Frame& frame)
        {
            auto scope = std::make_optional<AsyncPipelines::Scope>(device);
            const auto pipeline = device.makeRenderPipeline({.library = &library});
            auto pass = frame.beginPass({Graphics::Color {1.f, 0.f, 0.f, 1.f}});
            pass.setPipeline(pipeline);
            scope.reset();
            pass.draw(3);
        });

    check(drawn == pixelCount);
};

auto tFailure = test("AsyncPipelinesWeb/aRefusedPipelineIsCountedAndInvalid") = []
{
    if (!hasDevice())
        return;

    auto device = Device {};
    const auto library = drawingLibrary(device, "refused");
    const auto mismatched = RenderPipelineDescriptor {
        .library = &library, .colorFormat = PixelFormat::RGBA8Uint};

    auto scope = AsyncPipelines::Scope {device};
    const auto pipeline = device.makeRenderPipeline(mismatched);
    check(pipeline.isValid());

    settle(device);
    const auto stats = AsyncPipelines::stats(device);
    check(stats.requested == 1 && stats.ready == 0 && stats.failed == 1);
    check(!pipeline.isValid());

    const auto again = device.makeRenderPipeline(mismatched);
    check(!again.isValid());
    check(AsyncPipelines::stats(device).requested == 1);
};

auto tRetryDraws =
    test("AsyncPipelinesWeb/aPipelineRefusedInTheBackgroundIsRebuiltAndDraws") = []
{
    if (!hasDevice())
        return;

    auto& device = Device::shared();
    const auto library = drawingLibrary(device, "refused in passing");
    const auto descriptor = RenderPipelineDescriptor {.library = &library};
    const auto before = AsyncPipelines::stats(device);
    const auto builds = WatchedBuilds {true};

    auto scope = std::make_optional<AsyncPipelines::Scope>(device);
    const auto early = device.makeRenderPipeline(descriptor);
    settle(device);
    const auto madeRefused = device.makeRenderPipeline(descriptor);
    check(!early.isValid() && !madeRefused.isValid());
    check(counts(device, before.ready, before.failed + 1));
    scope.reset();

    check(greenPixels(madeRefused) == pixelCount);
    check(greenPixels(early) == pixelCount);
    check(early.isValid() && madeRefused.isValid());
    check(builds.onTheSpot() == 1 && builds.inBackground() == 1);
    check(counts(device, before.ready + 1, before.failed));
};

auto tRetryDispatches =
    test("AsyncPipelinesWeb/aKernelRefusedInTheBackgroundIsRebuiltAndRuns") = []
{
    if (!hasDevice())
        return;

    auto device = Device {};
    const auto library = kernelLibrary(device, "kernel refused in passing");
    const auto builds = WatchedBuilds {true};

    auto scope = std::make_optional<AsyncPipelines::Scope>(device);
    const auto early = device.makeComputePipeline(library);
    settle(device);
    check(!early.isValid());
    scope.reset();

    check(sumOfOnes(device, early) == (float) valueCount);
    check(sumOfOnes(device, early) == (float) valueCount);
    check(early.isValid());
    check(builds.onTheSpot() == 1 && builds.inBackground() == 1);
    check(counts(device, 1, 0));
};

auto tRetryAfterMidPass =
    test("AsyncPipelinesWeb/aRefusedPipelineSetInTheScopeAndDrawnAfterItDraws") = []
{
    if (!hasDevice())
        return;

    auto& device = Device::shared();
    const auto library = drawingLibrary(device, "refused, scope ends mid pass");
    const auto builds = WatchedBuilds {true};
    auto scope = std::make_optional<AsyncPipelines::Scope>(device);
    const auto pipeline = device.makeRenderPipeline({.library = &library});
    settle(device);

    const auto drawn = greenPixels(
        [&](Frame& frame)
        {
            auto pass = frame.beginPass({Graphics::Color {1.f, 0.f, 0.f, 1.f}});
            pass.setPipeline(pipeline);
            scope.reset();
            pass.draw(3);
        });

    check(drawn == pixelCount);
    check(builds.onTheSpot() == 1);
};

auto tOneRetry =
    test("AsyncPipelinesWeb/aBadPipelineIsTriedExactlyOnceMoreOutsideAScope") = []
{
    if (!hasDevice())
        return;

    auto device = Device {};
    const auto library = drawingLibrary(device, "refused twice");
    const auto mismatched = RenderPipelineDescriptor {
        .library = &library, .colorFormat = PixelFormat::RGBA8Uint};
    const auto builds = WatchedBuilds {false};

    auto scope = std::make_optional<AsyncPipelines::Scope>(device);
    const auto early = device.makeRenderPipeline(mismatched);
    settle(device);
    scope.reset();

    check(builds.onTheSpot() == 0 && builds.inBackground() == 1);

    for (auto i = 0; i < 3; ++i)
    {
        const auto another = device.makeRenderPipeline(mismatched);
        check(!another.isValid() && !early.isValid());
        check(builds.onTheSpot() == 1 && builds.inBackground() == 1);
        check(counts(device, 0, 1));
    }
};

auto tNoRetryAfterOnTheSpot =
    test("AsyncPipelinesWeb/aPipelineRefusedOutsideAScopeIsNotTriedAgain") = []
{
    if (!hasDevice())
        return;

    auto device = Device {};
    const auto library = drawingLibrary(device, "refused on the spot");
    const auto mismatched = RenderPipelineDescriptor {
        .library = &library, .colorFormat = PixelFormat::RGBA8Uint};
    const auto builds = WatchedBuilds {false};

    for (auto i = 0; i < 3; ++i)
        check(!device.makeRenderPipeline(mismatched).isValid());

    check(builds.onTheSpot() == 1 && builds.inBackground() == 0);
    check(counts(device, 0, 1));
};

auto tNoRetryInScope =
    test("AsyncPipelinesWeb/aRefusedPipelineIsNotTriedAgainInAScope") = []
{
    if (!hasDevice())
        return;

    auto& device = Device::shared();
    const auto library = drawingLibrary(device, "refused in a scope");
    const auto kernels = kernelLibrary(device, "refused in a scope");
    const auto before = AsyncPipelines::stats(device);
    const auto builds = WatchedBuilds {true};
    auto scope = AsyncPipelines::Scope {device};
    const auto early = device.makeRenderPipeline({.library = &library});
    const auto kernel = device.makeComputePipeline(kernels);
    settle(device);

    for (auto i = 0; i < 3; ++i)
    {
        const auto another = device.makeRenderPipeline({.library = &library});
        check(!another.isValid());
        check(greenPixels(early) == 0 && greenPixels(another) == 0);
        check(sumOfOnes(device, kernel) == 0.f);
    }

    check(builds.onTheSpot() == 0 && builds.inBackground() == 2);
    check(counts(device, before.ready, before.failed + 2));
};

auto tDestroyed = test("AsyncPipelinesWeb/ownersMayGoWhileAPipelineIsPending") = []
{
    if (!hasDevice())
        return;

    auto survivor = Device {};

    {
        auto scope = AsyncPipelines::Scope {survivor};
        const auto library = kernelLibrary(survivor, "abandoned");
        const auto pipeline = survivor.makeComputePipeline(library);
        check(AsyncPipelines::stats(survivor).pending() == 1);
    }

    settle(survivor);
    check(AsyncPipelines::stats(survivor).ready == 1);

    {
        auto device = std::make_optional<Device>();
        auto scope = AsyncPipelines::Scope {*device};

        {
            const auto library = drawingLibrary(*device, "abandoned device");
            const auto kernels = kernelLibrary(*device, "abandoned device");
            const auto drawing = device->makeRenderPipeline({.library = &library});
            const auto kernel = device->makeComputePipeline(kernels);
            check(AsyncPipelines::stats(*device).pending() == 2);
        }

        device.reset();
        Threads::runEventLoopFor(Time::MS {300});
    }
};

auto tDeviceLoss = test("AsyncPipelinesWeb/aLostDeviceEmptiesTheCache") = []
{
    if (!hasDevice())
        return;

    auto device = Device {};
    const auto library = kernelLibrary(device, "lost");
    const auto pipeline = device.makeComputePipeline(library);
    check(requested(device) == 1);

    setDeviceLost(true);
    check(requested(device) == 0);
    const auto whileLost = device.makeComputePipeline(library);
    check(requested(device) == 0);
    setDeviceLost(false);

    check(requested(device) == 0);
};
} // namespace AsyncPipelineTestsWeb
