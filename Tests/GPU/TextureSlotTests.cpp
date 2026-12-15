#include <eacp/TestSupport/Pixels.h>
#include "Common.h"

#include <array>
#include <string>

// A render stage binds a texture at every one of its sixteen slots at once,
// the codegen layer's included, and each slot reads its own texture. Sixteen
// one-texel textures, each a colour of its own, are drawn by one fragment
// shader that picks slot n for column n, so a slot that reads nothing, or reads
// another slot's texture, shows as a wrong column. On D3D12 the slots past the
// eighth are the registers the storage buffers held before they moved to t16.
//
// Self-skips without a GPU device.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::Testing;

namespace TextureSlotTests
{
namespace
{
constexpr auto columns = maxTextureSlots;
constexpr auto rows = 2;

const std::array<std::string, maxTextureSlots>& imageNames()
{
    static const auto names = []
    {
        auto made = std::array<std::string, maxTextureSlots> {};

        for (auto slot = 0; slot < maxTextureSlots; ++slot)
            made[slot] = "image" + std::to_string(slot);

        return made;
    }();

    return names;
}

int redOf(int slot)
{
    return 16 * slot + 8;
}

int greenOf(int slot)
{
    return 255 - redOf(slot);
}

int blueOf(int slot)
{
    return (slot % 4) * 85;
}

// RGBA8, little-endian: A B G R.
std::uint32_t packedColourOf(int slot)
{
    return 0xff000000u | (static_cast<std::uint32_t>(blueOf(slot)) << 16)
           | (static_cast<std::uint32_t>(greenOf(slot)) << 8)
           | static_cast<std::uint32_t>(redOf(slot));
}

Texture makeOneTexel(int slot)
{
    const auto texel = packedColourOf(slot);
    auto descriptor = TextureDescriptor {
        .width = 1, .height = 1, .format = TextureFormat::RGBA8Unorm};

    return Device::shared().makeTexture(descriptor, &texel);
}

struct EverySlotShader final : ShaderProgram
{
    EverySlotShader() { compile(); }

    void define() override
    {
        auto position = vertexInput(&TexturedQuadVertex::position);
        auto uv = varying(vertexInput(&TexturedQuadVertex::uv));

        setPosition(float4(position, 0.f, 1.f));

        auto column = uv.x() * static_cast<float>(columns);
        auto colour = sample(images[0], uv);

        for (auto slot = 1; slot < maxTextureSlots; ++slot)
            colour = select(column >= static_cast<float>(slot),
                            sample(images[slot], uv),
                            colour);

        setFragment(colour);
    }

    void reflectMembers(ShaderVisitor& visitor) override
    {
        for (auto slot = 0; slot < maxTextureSlots; ++slot)
            visitor(imageNames()[slot].c_str(), images[slot]);
    }

    std::array<Uniform<Texture2D>, maxTextureSlots> images;
};

struct EverySlotView final : GPUView
{
    EverySlotView()
    {
        setSampleCount(1);

        for (auto slot = 0; slot < maxTextureSlots; ++slot)
            textures.add(makeOneTexel(slot));

        for (auto slot = 0; slot < maxTextureSlots; ++slot)
            shader.images[slot] = textures[slot];

        shader.setVertices(fullTexturedQuad, 6);
        shader.prepare(sampleCount());
    }

    bool isReady() const
    {
        for (const auto& texture: textures)
            if (!texture.isValid())
                return false;

        return true;
    }

    void render(Frame& frame) override
    {
        auto pass = frame.beginPass({{0.f, 0.f, 0.f, 1.f}});
        pass.draw(shader);
    }

    Vector<Texture> textures;
    EverySlotShader shader;
};

int countWrongColumns(const Graphics::Image& image)
{
    auto wrong = 0;

    for (auto x = 0; x < columns; ++x)
        for (auto y = 0; y < rows; ++y)
            if (!isNearRgb8(image.at(x, y), redOf(x), greenOf(x), blueOf(x), 2))
            {
                ++wrong;
                break;
            }

    return wrong;
}
} // namespace

auto tSlotCount = test("TextureSlot/theDeviceHasSixteenSlotsAStage") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    check(device.maxTextureSlots() == maxTextureSlots);
    check(device.maxSamplerSlots() <= device.maxTextureSlots());

    if constexpr (Platform::isWindows())
        check(device.maxSamplerSlots() == 8);
    else
        check(device.maxSamplerSlots() == device.maxTextureSlots());
};

auto tEverySlot = test("TextureSlot/eachOfSixteenSlotsReadsItsOwnTexture") = []
{
    if (!Device::shared().isValid())
        return;

    auto view = EverySlotView {};

    if (!view.isReady())
        return;

    view.setBounds({0.f, 0.f, (float) columns, (float) rows});
    auto image = view.renderToImage(1.f);

    check(image.isValid() && image.width() == columns);
    check(countWrongColumns(image) == 0);
};
} // namespace TextureSlotTests
