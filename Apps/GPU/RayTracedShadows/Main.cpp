#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/GPU/Dxc/DxcResource.h>
#include <eacp/GPU/GPU.h>
#include <eacp/Graphics/Graphics.h>

#include <Gallery/Demo.h>
#include <Gallery/HeadlessCheck.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <string>

// Shadows by ray queries: every pixel the rasterizer shades asks the
// scene whether anything lies between it and the light, with one traceAnyHit
// from its world position toward the light. No shadow map, no volumes, no
// resolution to choose: the answer is exact per pixel.
//
// The occluders - a spinning cube and two spheres, generated here - are
// bottom-level acceleration structures built once from the very vertex
// buffers they are drawn from. A top-level structure places them, refitted
// every frame as the cube turns, and the fragment shader traces against it
// through a Uniform<AccelerationStructure> member. The light circles the
// scene, so the shadows sweep across the ground.
//
// Where Device::supportsRayQueries() is false - WebGPU, and every device
// without ray-tracing hardware - the same shader traces through eacp's compute
// fallback, and so does every device with EACP_RAY_QUERY_FALLBACK=1 set. A
// log line names the path.
//
// Run with --check to render one frame headlessly, with and without the
// traced shadows, and print how much of the frame the shadows darkened.

namespace RayTracedShadowsDemo
{
using namespace eacp;
using namespace GPU;
using namespace Maths;

struct SceneVertex
{
    Vec3 position;
    Vec3 normal;
};

namespace
{
constexpr auto groundExtent = 7.f;
constexpr auto lightRadius = 3.2f;
constexpr auto lightHeight = 4.2f;
constexpr auto ambientLevel = 0.18f;
constexpr auto occluderMask = 1u;
constexpr auto occluderCount = 3;

constexpr Vec3 cubeCorners[8] = {
    {-1.f, -1.f, -1.f},
    {1.f, -1.f, -1.f},
    {1.f, 1.f, -1.f},
    {-1.f, 1.f, -1.f},
    {-1.f, -1.f, 1.f},
    {1.f, -1.f, 1.f},
    {1.f, 1.f, 1.f},
    {-1.f, 1.f, 1.f},
};

// Counter-clockwise seen from outside: eacp's front face.
constexpr int cubeFaces[6][4] = {
    {4, 5, 6, 7},
    {1, 0, 3, 2},
    {5, 1, 2, 6},
    {0, 4, 7, 3},
    {3, 7, 6, 2},
    {0, 1, 5, 4},
};

void addQuad(Vector<SceneVertex>& out, Vec3 a, Vec3 b, Vec3 c, Vec3 d)
{
    auto normal = normalize(cross(b - a, c - a));

    for (auto corner: {a, b, c, a, c, d})
        out.add({corner, normal});
}

Vector<SceneVertex> makeGround()
{
    auto vertices = Vector<SceneVertex> {};
    addQuad(vertices,
            {-groundExtent, 0.f, groundExtent},
            {groundExtent, 0.f, groundExtent},
            {groundExtent, 0.f, -groundExtent},
            {-groundExtent, 0.f, -groundExtent});
    return vertices;
}

Vector<SceneVertex> makeCube()
{
    auto vertices = Vector<SceneVertex> {};

    for (const auto& face: cubeFaces)
        addQuad(vertices,
                cubeCorners[face[0]],
                cubeCorners[face[1]],
                cubeCorners[face[2]],
                cubeCorners[face[3]]);

    return vertices;
}

// The unit sphere in latitude bands, as a plain triangle list: every three
// vertices are a triangle, which is also how its bottom-level structure reads
// the buffer.
Vector<SceneVertex> makeSphere(int bands = 24, int segments = 48)
{
    auto pointAt = [&](int band, int segment)
    {
        auto theta = std::numbers::pi_v<float> * (float) band / (float) bands;
        auto phi =
            2.f * std::numbers::pi_v<float> * (float) segment / (float) segments;
        auto point = Vec3 {std::sin(theta) * std::cos(phi),
                           std::cos(theta),
                           std::sin(theta) * std::sin(phi)};
        return SceneVertex {point, point};
    };

    auto vertices = Vector<SceneVertex> {};

    for (auto band = 0; band < bands; ++band)
        for (auto segment = 0; segment < segments; ++segment)
        {
            auto topLeft = pointAt(band, segment);
            auto topRight = pointAt(band, segment + 1);
            auto bottomLeft = pointAt(band + 1, segment);
            auto bottomRight = pointAt(band + 1, segment + 1);

            for (const auto& vertex: {topLeft, bottomRight, bottomLeft})
                vertices.add(vertex);

            for (const auto& vertex: {topLeft, topRight, bottomRight})
                vertices.add(vertex);
        }

    return vertices;
}

// A mesh drawn from its vertex buffer and, where the device traces rays, a
// bottom-level structure made of the same buffer: a position is the first
// three floats of each vertex, so the structure reads it in place.
struct Mesh
{
    explicit Mesh(const Vector<SceneVertex>& vertices)
        : vertexCount(vertices.size())
        , buffer(Device::shared().makeBuffer(vertices))
        , structure(Device::shared(), {trianglesOf(buffer, vertexCount)})
    {
    }

    static RayTracingTriangles trianglesOf(const Buffer& buffer, int count)
    {
        auto run = RayTracingTriangles {};
        run.vertices = BufferRange::of(buffer);
        run.vertexCount = count;
        run.vertexStride = sizeof(SceneVertex);
        return run;
    }

    int vertexCount;
    Buffer buffer;
    BottomLevelAccelerationStructure structure;
};

// Lambert from a point light plus ambient, scaled by how much light reaches
// the point - all of it, or none where a shadow ray was blocked.
Float4 shade(const Float3& worldPosition,
             const Float3& worldNormal,
             const Float3& lightPoint,
             const Float3& baseColor,
             const Float& glow,
             const Float& lightReaching)
{
    auto toLight = normalize(lightPoint - worldPosition);
    auto lambert = max(dot(worldNormal, toLight), 0.f) * lightReaching;
    return float4(baseColor * (ambientLevel + lambert + glow), 1.f);
}

// The scene lit and unshadowed: what a device without ray queries draws.
struct LitShader final : ShaderProgram
{
    LitShader() { compile(); }

    void define() override
    {
        auto position = vertexInput(&SceneVertex::position);
        auto normal = vertexInput(&SceneVertex::normal);
        auto world = model * float4(position, 1.f);

        setPosition(viewProjection * world);

        auto worldPosition = varying(world.xyz());
        auto worldNormal = normalize(varying((model * float4(normal, 0.f)).xyz()));

        setFragment(shade(
            worldPosition, worldNormal, lightPoint, baseColor, glow, constant(1.f)));
    }

    Uniform<Float4x4> viewProjection;
    Uniform<Float4x4> model;
    Uniform<Float3> lightPoint;
    Uniform<Float3> baseColor;
    Uniform<Float> glow;

    EACP_SHADER(viewProjection, model, lightPoint, baseColor, glow)
};

// The same, with a shadow ray per pixel. Its direction is the whole way to
// the light and tMax is one, so the ray ends at the light: an occluder beyond
// the light casts nothing. It starts a little off the surface along the
// normal, so the surface does not shadow itself.
struct TracedShader final : ShaderProgram
{
    TracedShader() { compile(); }

    void define() override
    {
        auto position = vertexInput(&SceneVertex::position);
        auto normal = vertexInput(&SceneVertex::normal);
        auto world = model * float4(position, 1.f);

        setPosition(viewProjection * world);

        auto worldPosition = varying(world.xyz());
        auto worldNormal = normalize(varying((model * float4(normal, 0.f)).xyz()));

        auto origin = worldPosition + worldNormal * 0.01f;
        auto ray = RayDescription {
            origin, constant(0.001f), lightPoint - origin, constant(1.f)};
        auto blocked = traceAnyHit(scene, ray, occluderMask);

        setFragment(shade(worldPosition,
                          worldNormal,
                          lightPoint,
                          baseColor,
                          glow,
                          select(blocked, 0.f, 1.f)));
    }

    Uniform<Float4x4> viewProjection;
    Uniform<Float4x4> model;
    Uniform<Float3> lightPoint;
    Uniform<Float3> baseColor;
    Uniform<Float> glow;
    Uniform<AccelerationStructure> scene;

    EACP_SHADER(viewProjection, model, lightPoint, baseColor, glow, scene)
};

struct Placement
{
    const Mesh* mesh;
    Mat4 model;
    Vec3 color;
    float glow = 0.f;
};

Graphics::WindowOptions windowOptions()
{
    return {.title = "eacp GPU - Ray Traced Shadows",
            .width = 960,
            .height = 600,
            .minWidth = 480,
            .minHeight = 300};
}
} // namespace

struct RayTracedShadowsView final : GPUView
{
    RayTracedShadowsView()
        : RayTracedShadowsView(true)
    {
    }

    explicit RayTracedShadowsView(bool traceShadows)
        : ground(makeGround())
        , cube(makeCube())
        , sphere(makeSphere())
        , scene(Device::shared(),
                occluderCount,
                AccelerationStructureUsage::Refittable)
    {
        setDepth(true);

        auto descriptor = RenderPipelineDescriptor {};
        descriptor.sampleCount = sampleCount();
        descriptor.depth = true;
        descriptor.depthWrite = true;
        descriptor.cullMode = CullMode::Back;

        lit.prepare(descriptor);

        if (traceShadows)
        {
            traced.emplace();
            traced->prepare(descriptor);

            if (!traced->pipeline().isValid())
            {
                traced.reset();
                LOG("RayTracedShadows: the shadow shader did not build on ",
                    Device::shared().name(),
                    "; the scene is drawn without shadows");
            }
            else
            {
                LOG("RayTracedShadows: ",
                    Device::shared().name(),
                    " traces with ",
                    pathName());
            }
        }

        setContinuous(true);
    }

    bool tracesShadows() const { return traced.has_value(); }

    static const char* pathName()
    {
        return Device::shared().usesRayQueryFallback() ? "the compute fallback"
                                                       : "hardware ray queries";
    }

    void update(Threads::FrameTime time) override
    {
        lightAngle += 0.5f * (float) time.delta;
        spin += 0.8f * (float) time.delta;
    }

    Vec3 lightPosition() const
    {
        return {lightRadius * std::cos(lightAngle),
                lightHeight,
                lightRadius * std::sin(lightAngle)};
    }

    Vector<Placement> occluders() const
    {
        auto cubeModel = Mat4::translation({-1.5f, 1.1f, -0.4f})
                         * Mat4::rotationY(spin) * Mat4::rotationX(0.5f)
                         * Mat4::scale(0.75f);

        return {
            Placement {&cube, cubeModel, {0.86f, 0.52f, 0.30f}},
            Placement {&sphere,
                       Mat4::translation({1.4f, 1.f, -0.2f}),
                       {0.35f, 0.62f, 0.86f}},
            Placement {&sphere,
                       Mat4::translation({0.1f, 0.55f, 1.7f}) * Mat4::scale(0.55f),
                       {0.55f, 0.80f, 0.42f}},
        };
    }

    // The occluders' bottom levels once, then the top level placing them: a
    // build the first time, a refit after, the instances being the same three
    // moved.
    void updateScene(Frame& frame, const Vector<Placement>& placed)
    {
        if (!sceneBuilt)
        {
            frame.build(cube.structure);
            frame.build(sphere.structure);
        }

        AccelerationStructureInstance instances[occluderCount];

        for (auto index = 0; index < occluderCount; ++index)
            instances[index] = {.transform = placed[index].model,
                                .geometry = &placed[index].mesh->structure,
                                .id = (std::uint32_t) index,
                                .mask = occluderMask};

        if (sceneBuilt)
            frame.refit(scene, instances);
        else
            frame.build(scene, instances);

        sceneBuilt = true;
    }

    template <typename Shader>
    void drawScene(RenderPass& pass,
                   Shader& shader,
                   const Mat4& viewProjection,
                   const Vector<Placement>& placed)
    {
        shader.viewProjection = viewProjection;
        shader.lightPoint = lightPosition();

        auto drawMesh = [&](const Placement& placement)
        {
            shader.model = placement.model;
            shader.baseColor = placement.color;
            shader.glow = placement.glow;
            pass.bind(shader, placement.mesh->buffer);
            pass.draw(placement.mesh->vertexCount, 0);
        };

        drawMesh({&ground, Mat4 {}, {0.62f, 0.62f, 0.66f}});

        for (const auto& placement: placed)
            drawMesh(placement);

        drawMesh({&sphere,
                  Mat4::translation(lightPosition()) * Mat4::scale(0.12f),
                  {1.f, 0.92f, 0.7f},
                  4.f});
    }

    void render(Frame& frame) override
    {
        auto placed = occluders();

        if (traced)
        {
            updateScene(frame, placed);
            traced->scene = scene;
        }

        auto pass = frame.beginPass({Graphics::Color {0.07f, 0.08f, 0.10f}});

        auto width = (float) pass.targetWidth();
        auto height = (float) pass.targetHeight();

        if (width <= 0.f || height <= 0.f)
            return;

        auto view =
            Mat4::lookAt({0.f, 5.5f, 8.5f}, {0.f, 0.6f, 0.f}, {0.f, 1.f, 0.f});
        auto projection =
            Mat4::perspective(width / height, radians(45.f), 0.1f, 100.f);
        auto viewProjection = projection * view;

        if (traced)
            drawScene(pass, *traced, viewProjection, placed);
        else
            drawScene(pass, lit, viewProjection, placed);
    }

    Mesh ground;
    Mesh cube;
    Mesh sphere;
    TopLevelAccelerationStructure scene;
    bool sceneBuilt = false;

    LitShader lit;
    std::optional<TracedShader> traced;

    float lightAngle = 0.6f;
    float spin = 0.f;
};

namespace
{
// One frame with no window, rendered twice - traced and not - and compared: a
// shadow is a pixel the traced frame drew darker. Every device traces, on
// hardware ray queries or the compute fallback, so a frame with no shadows is
// a failure.
int checkShadows()
{
    constexpr auto width = 160.f;
    constexpr auto height = 100.f;

    if (!Device::shared().isValid())
    {
        Console::print("no GPU device");
        return 1;
    }

    auto traced = RayTracedShadowsView {};
    traced.setBounds({0.f, 0.f, width, height});

    auto image = traced.renderToImage(1.f);

    if (!traced.tracesShadows())
    {
        Console::print(Strings::format("{}: the shadow shader did not build",
                                       Device::shared().name()));
        return 1;
    }

    if (!image.isValid())
    {
        Console::print("the frame could not be read back");
        return 1;
    }

    auto unshadowed = RayTracedShadowsView {false};
    unshadowed.setBounds({0.f, 0.f, width, height});

    auto control = unshadowed.renderToImage(1.f);

    auto isShadowed = [&](int x, int y)
    { return control.at(x, y).luminance() - image.at(x, y).luminance() > 0.05f; };

    auto darkened = 0;

    for (auto y = 0; y < (int) height; ++y)
        for (auto x = 0; x < (int) width; ++x)
            if (isShadowed(x, y))
                ++darkened;

    // The frame at a quarter of its height and half its width: # where the
    // traced frame is darker, the luminance ramp elsewhere.
    const char* ramp = " .:-=+*%@";

    for (auto y = 0; y < (int) height; y += 4)
    {
        auto row = std::string {};

        for (auto x = 0; x < (int) width; x += 2)
        {
            auto step = (int) (image.at(x, y).luminance() * 8.999f);
            row += isShadowed(x, y) ? '#' : ramp[std::clamp(step, 0, 8)];
        }

        Console::print(row);
    }

    auto fraction = (float) darkened / (width * height);

    Console::print(Strings::format("{} ({}): shadowed pixels {:.1f}% of the frame",
                                   Device::shared().name(),
                                   RayTracedShadowsView::pathName(),
                                   100.f * fraction));

    return fraction > 0.01f ? 0 : 1;
}
} // namespace
} // namespace RayTracedShadowsDemo

EACP_DEMO(RayTracedShadows)
{
    // On D3D12 a shader that traces compiles only through DXC, fetched once.
    Dxc::enableFromOnlineResource();

    return Gallery::runOrCheck(
        argc,
        argv,
        "RayTracedShadows",
        "Shadows traced per pixel by ray queries.",
        checkShadows,
        []
        { return Graphics::runWindowedApp<RayTracedShadowsView>(windowOptions()); });
}
