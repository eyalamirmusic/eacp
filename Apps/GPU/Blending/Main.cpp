#include <eacp/GPU/GPU.h>

#include <Gallery/Demo.h>
#include <Gallery/PanelLabels.h>

#include <cmath>

namespace BlendingDemo
{
using namespace eacp;
using namespace GPU;
using namespace Maths;

namespace
{
constexpr int viewWidth = 900;
constexpr int viewHeight = 360;

// A Venn-triangle of three overlapping RGB circles, drawn as real triangle-list
// geometry (no shader masking) so the None mode has no outside-the-circle
// alpha=0 pixels to worry about. The alpha and clear colour are tuned so each
// panel is visually distinct from the others at a glance:
//   None:       Blue circle (drawn last) overwrites everything it touches.
//   AlphaBlend: Straight-alpha over: overlaps mix murkily, blue-tinted.
//   Additive:   Two-way overlaps saturate into secondaries (yellow / magenta /
//               cyan); the three-way overlap brightens toward white.
constexpr float circleRadius = 0.20f;
constexpr float circleAlpha = 0.75f;
constexpr int circleSegments = 64;
constexpr float centerDistance = 0.15f; // origin to each circle centre

struct Vertex
{
    float position[2];
    float color[4];
};

struct Uniforms
{
    float panelOffsetX;
};

struct CircleSpec
{
    float centerX;
    float centerY;
    float r;
    float g;
    float b;
};

// Equilateral triangle around the origin: R at the top, G bottom-left, B
// bottom-right. sin(120 deg) = sqrt(3)/2, cos(120 deg) = -1/2. Precomputed so
// `circles` stays constexpr and dodges runtime static init.
constexpr float sin120 = 0.8660254f;
constexpr float cos120 = -0.5f;

constexpr CircleSpec circles[] = {
    {0.f, +centerDistance, 1.f, 0.f, 0.f},
    {-centerDistance * sin120, +centerDistance * cos120, 0.f, 1.f, 0.f},
    {+centerDistance * sin120, +centerDistance * cos120, 0.f, 0.f, 1.f},
};

// Real triangle-list mesh per circle: segments triangles of shape
// (centre, rim[i], rim[i+1]). No fragment discard, no shader masking.
void appendCircle(Vector<Vertex>& out, const CircleSpec& c)
{
    for (auto i = 0; i < circleSegments; ++i)
    {
        const auto a0 = (float) i / (float) circleSegments * twoPi;
        const auto a1 = (float) (i + 1) / (float) circleSegments * twoPi;

        const Vertex centre {{c.centerX, c.centerY}, {c.r, c.g, c.b, circleAlpha}};
        const Vertex rim0 {{c.centerX + circleRadius * std::cos(a0),
                            c.centerY + circleRadius * std::sin(a0)},
                           {c.r, c.g, c.b, circleAlpha}};
        const Vertex rim1 {{c.centerX + circleRadius * std::cos(a1),
                            c.centerY + circleRadius * std::sin(a1)},
                           {c.r, c.g, c.b, circleAlpha}};

        out.add(centre);
        out.add(rim0);
        out.add(rim1);
    }
}

Vector<Vertex> buildCircleMesh()
{
    auto out = Vector<Vertex> {};
    out.reserve((int) (sizeof(circles) / sizeof(circles[0])) * circleSegments * 3);
    for (const auto& c: circles)
        appendCircle(out, c);
    return out;
}

// Trivial passthrough that translates by the uniform. Fragment emits the vertex
// colour untouched - the pipeline's blend mode does the compositing.
GeneratedShader makeBlendingShader()
{
    auto builder = ShaderBuilder {};

    auto position = builder.vertexInput<Float2>();
    auto color = builder.vertexInput<Float4>();
    auto panelOffsetX = builder.uniform<Float>();
    auto varyingColor = builder.varying(color);

    builder.position(float4(position.x() + panelOffsetX, position.y(), 0.0f, 1.0f));
    builder.fragment(varyingColor);
    return builder.build();
}

Graphics::WindowOptions windowOptions()
{
    auto options = Graphics::WindowOptions {};
    options.width = viewWidth;
    options.height = viewHeight;
    options.title = "eacp GPU - Blending";
    return options;
}
} // namespace

// Three panels, one per BlendMode, sharing one vertex buffer and one shader.
// The visual difference is the whole point of the example: identical geometry,
// identical fragment output, three different composition rules.
struct BlendingView final : GPUView
{
    BlendingView()
        : shader(makeBlendingShader())
        , vertexData(buildCircleMesh())
        , vertexBuffer(Device::shared().makeBuffer(
              vertexData.data(), vertexData.size() * (int) sizeof(Vertex)))
        , library(Device::shared().makeShaderLibrary(shader.source))
        , none(makePipeline(BlendMode::None))
        , alphaBlend(makePipeline(BlendMode::AlphaBlend))
        , additive(makePipeline(BlendMode::Additive))
    {
    }

    RenderPipeline makePipeline(BlendMode mode)
    {
        auto descriptor = RenderPipelineDescriptor {};
        descriptor.library = &library;
        descriptor.sampleCount = sampleCount();
        descriptor.vertexLayout = shader.vertexLayout;
        descriptor.blendMode = mode;
        return Device::shared().makeRenderPipeline(descriptor);
    }

    void drawPanel(RenderPass& pass,
                   const RenderPipeline& pipeline,
                   float panelOffsetX)
    {
        auto uniforms = Uniforms {panelOffsetX};
        pass.setPipeline(pipeline);
        pass.setVertexBuffer(vertexBuffer);
        pass.setVertexBytes(&uniforms, sizeof(uniforms), 0);
        pass.draw(vertexData.size());
    }

    void render(Frame& frame) override
    {
        // Near-black clear so additive's overlap has room to brighten toward
        // white without the single-circle regions saturating. Contrast for the
        // labels is fine at the top and bottom margins where no circles land.
        auto pass = frame.beginPass({Graphics::Color {0.05f, 0.05f, 0.07f}});
        drawPanel(pass, none, -2.0f / 3.0f);
        drawPanel(pass, alphaBlend, 0.0f);
        drawPanel(pass, additive, +2.0f / 3.0f);
    }

    GeneratedShader shader;
    Vector<Vertex> vertexData;
    Buffer vertexBuffer;
    ShaderLibrary library;
    RenderPipeline none;
    RenderPipeline alphaBlend;
    RenderPipeline additive;
};

// Root container: fills the window and stretches both children to the same
// bounds. eacp z-order is insertion order, so BlendingView (added first) sits
// underneath the labels (added second), drawn by the platform 2D pipeline on a
// surface that is transparent except where the text lands.
struct RootView final : Graphics::View
{
    void resized() override
    {
        for (auto* child: getSubviews())
            child->setBounds(getLocalBounds());
    }
};

struct BlendingApp
{
    BlendingApp()
    {
        root.addSubview(blending);
        root.addSubview(labels);
    }

    RootView root;
    BlendingView blending;
    Gallery::PanelLabels labels {{{"None", "blue overwrites all"},
                                  {"AlphaBlend", "murky blue-tinted mix"},
                                  {"Additive", "overlaps -> WHITE"}}};
    Graphics::Window window {root, windowOptions()};
};
} // namespace BlendingDemo

EACP_DEMO(Blending)
{
    return eacp::Apps::run<BlendingApp>();
}
