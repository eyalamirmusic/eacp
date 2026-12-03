#include "Common.h"

#include <eacp/Core/Threads/EventLoop.h>

#include <chrono>
#include <cstdint>
#include <optional>

// A GPUView on the page's canvas renders into the texture the canvas context
// hands out for the turn, which the page presents and expires at its next
// rendering update. A frame whose render builds pipelines - the lazy
// first-frame build every app does - must still draw and present that frame,
// whether it runs from main()'s stack (which a nested pump can suspend) or from
// the browser's animation frame (which cannot).

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace PresentTestsWeb
{
namespace
{
constexpr auto presentTimeout = Time::MS {5000};

// Longer than two of the page's frames, so that a frame which suspended to
// build its pipelines would cross a rendering update every time.
constexpr auto buildingTime = std::chrono::milliseconds {40};

// Spread evenly over buildingTime, so a build that suspended would always
// follow a missed rendering update. Few, because each one is a pipeline and an
// error scope sent to the GPU process within one task: a burst of hundreds made
// Chrome drop the page's WebGPU connection on CI's SwiftShader adapter.
constexpr auto buildsPerFrame = 8;

bool canTest()
{
    return Device::shared().isValid();
}

// Green over a red clear, from a pipeline built inside the frame -
// buildsPerFrame times over buildingTime - then the frame's picture copied out.
struct LazyPipelineView final : GPUView
{
    // The canvas context's texture is a copy source only when asked for.
    LazyPipelineView()
    {
        setSampleCount(1);
        setReadableDrawable(true);
    }

    // Protected on GPUView; a test is that subclass.
    using GPUView::renderNow;

    void render(Frame& frame) override
    {
        if (!pipeline || buildEachFrame)
            buildPipelines();

        auto pass = frame.beginPass({{1.f, 0.f, 0.f, 1.f}});
        pass.setPipeline(*pipeline);
        pass.setVertexBuffer(vertexBuffer);
        pass.draw(3);
        pass.end();

        const auto size = frame.pixelSize();
        auto descriptor = TextureDescriptor {};
        descriptor.width = static_cast<int>(size.x);
        descriptor.height = static_cast<int>(size.y);
        descriptor.format = frame.drawableFormat();
        copy = Device::shared().makeTexture(descriptor);
        copied = frame.copyDrawable(*copy);

        ++renders;
    }

    void buildPipelines()
    {
        const auto start = std::chrono::steady_clock::now();

        for (auto build = 1; build <= buildsPerFrame; ++build)
        {
            pipeline.emplace(makePipeline());
            spinUntil(start + buildingTime * build / buildsPerFrame);
        }
    }

    static void spinUntil(std::chrono::steady_clock::time_point deadline)
    {
        while (std::chrono::steady_clock::now() < deadline)
        {
        }
    }

    RenderPipeline makePipeline()
    {
        auto descriptor = RenderPipelineDescriptor {};
        descriptor.library = &library;
        descriptor.sampleCount = sampleCount();
        descriptor.vertexLayout.attribute(VertexFormat::Float2, 0);
        descriptor.vertexLayout.stride = sizeof(float) * 2;

        return Device::shared().makeRenderPipeline(descriptor);
    }

    static constexpr float fullScreenTriangle[] = {-1.f, -1.f, 3.f, -1.f, -1.f, 3.f};

    ShaderLibrary library {
        Device::shared().makeShaderLibrary(nativeShaderSource("Scissor/green")
                                               .withVertex("vertexMain")
                                               .withFragment("fragmentMain"))};
    Buffer vertexBuffer {Device::shared().makeBuffer(fullScreenTriangle)};
    std::optional<RenderPipeline> pipeline;
    std::optional<Texture> copy;
    bool buildEachFrame = false;
    bool copied = false;
    int renders = 0;
};

bool isGreen(const Texture& texture)
{
    if (!texture.isValid() || texture.width() <= 0 || texture.height() <= 0)
        return false;

    auto bytes = Vector<std::uint8_t> {};
    bytes.resize(static_cast<std::size_t>(texture.width() * texture.height() * 4));
    texture.read(bytes.data());

    const auto bgra = texture.format() == TextureFormat::BGRA8Unorm;
    const auto texel = static_cast<std::size_t>(
        ((texture.height() / 2) * texture.width() + texture.width() / 2) * 4);
    const auto red = bytes[texel + (bgra ? 2 : 0)];
    const auto green = bytes[texel + 1];

    return green > 200 && red < 50;
}

Graphics::WindowOptions windowOptions()
{
    auto options = Graphics::WindowOptions {};
    options.title = "eacp web present tests";
    options.width = 64;
    options.height = 64;
    return options;
}
} // namespace

auto tFrameFromMain = test("WebPresent/pipelinesBuiltInAFrameFromMainDraw") = []
{
    if (!canTest())
        return;

    auto view = LazyPipelineView {};
    auto window = Graphics::Window {windowOptions()};
    window.setContentView(view);
    window.setVisible(true);

    check(Threads::runEventLoopUntil([&] { return view.renders > 0; },
                                     presentTimeout));

    view.pipeline.reset();
    const auto before = view.renders;
    view.renderNow();

    check(view.renders == before + 1, "renderNow() did not render");
    check(view.pipeline.has_value() && view.pipeline->isValid());
    check(view.copied);
    check(view.copy.has_value() && isGreen(*view.copy),
          "the frame that built its pipelines did not draw");
};

auto tFrameFromTheBrowser =
    test("WebPresent/pipelinesBuiltInAnAnimationFrameDraw") = []
{
    if (!canTest())
        return;

    auto view = LazyPipelineView {};
    auto window = Graphics::Window {windowOptions()};
    window.setContentView(view);
    window.setVisible(true);
    view.buildEachFrame = true;
    view.setContinuous(true);

    check(Threads::runEventLoopUntil([&] { return view.renders >= 3; },
                                     presentTimeout));
    view.setContinuous(false);

    check(view.pipeline.has_value() && view.pipeline->isValid());
    check(view.copied);
    check(view.copy.has_value() && isGreen(*view.copy),
          "a frame from the browser did not draw");
};
} // namespace PresentTestsWeb
