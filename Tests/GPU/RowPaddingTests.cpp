#include "Common.h"

// Copies between textures and memory at widths whose rows do and do not fill
// D3D12's 256-byte row pitch, every texel checked through the last row's end.
//
// Self-skips without a device.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace RowPaddingTests
{
namespace
{
constexpr auto paddedWidth = 41;
constexpr auto unpaddedWidth = 64;
constexpr auto testHeight = 27;
constexpr auto testDepth = 3;

Vector<std::uint32_t> distinctTexels(int count)
{
    auto texels = Vector<std::uint32_t> {};

    for (auto index = 0; index < count; ++index)
        texels.add(0xff000000u | (std::uint32_t) (index * 1031 + 1));

    return texels;
}

void checkRoundTrip(int width)
{
    if (!hasDevice())
        return;

    const auto texels = distinctTexels(width * testHeight);
    const auto texture = Device::shared().makeTexture(
        {.width = width, .height = testHeight}, texels.data());

    check(texture.isValid());
    check(readLevel(texture, 0) == texels);
}

void checkVolumeRoundTrip(int width)
{
    if (!hasDevice())
        return;

    const auto texels = distinctTexels(width * testHeight * testDepth);
    const auto texture = Device::shared().makeTexture({.width = width,
                                                       .height = testHeight,
                                                       .kind = TextureType::ThreeD,
                                                       .volumeDepth = testDepth},
                                                      texels.data());

    check(texture.isValid());

    auto read = Vector<std::uint32_t> {};
    read.resize(texels.size());
    texture.readSubresource(TextureRegion::wholeLevel(0), read.data());

    check(read == texels);
}

void checkMipLevelRoundTrip(int levelWidth)
{
    if (!hasDevice())
        return;

    const auto base = distinctTexels(levelWidth * 2 * testHeight * 2);
    auto texture = Device::shared().makeTexture(
        {.width = levelWidth * 2, .height = testHeight * 2, .mipmapped = true},
        base.data());

    check(texture.isValid());

    const auto texels = distinctTexels(levelWidth * testHeight);
    texture.updateSubresource(TextureRegion::wholeLevel(1), texels.data());

    check(readLevel(texture, 1) == texels);
}

struct SolidShader final : ShaderProgram
{
    SolidShader() { compile(); }

    void define() override
    {
        auto position = vertexInput(&QuadVertex::position);

        setPosition(float4(position, 0.f, 1.f));
        setFragment(float4(color, 1.f));
    }

    Uniform<Float3> color;

    EACP_SHADER(color)
};

// Red, with a green last row and a blue last column.
struct EdgesView final : GPUView
{
    explicit EdgesView(int width)
        : width(width)
    {
        setSampleCount(1);
        setBounds({0.f, 0.f, (float) width, (float) testHeight});

        lastRow.setVertices(fullQuad);
        lastRow.prepare(1);
        lastRow.color = {0.f, 1.f, 0.f};

        lastColumn.setVertices(fullQuad);
        lastColumn.prepare(1);
        lastColumn.color = {0.f, 0.f, 1.f};
    }

    void render(Frame& frame) override
    {
        auto pass = frame.beginPass({{1.f, 0.f, 0.f, 1.f}});

        pass.setScissorRect({0.f, testHeight - 1.f, (float) width, 1.f});
        pass.draw(lastRow);

        pass.setScissorRect({width - 1.f, 0.f, 1.f, (float) testHeight});
        pass.draw(lastColumn);
    }

    int width;
    SolidShader lastRow;
    SolidShader lastColumn;
};

bool isEdgesPixel(const Graphics::Color& pixel, int x, int y, int width)
{
    if (!isOpaque(pixel))
        return false;

    if (x == width - 1)
        return isBlue(pixel);

    return y == testHeight - 1 ? isGreen(pixel) : isRed(pixel);
}

void checkRenderedView(int width)
{
    if (!hasDevice())
        return;

    auto view = EdgesView {width};
    const auto image = view.renderToImage(1.f);

    check(image.width() == width);
    check(image.height() == testHeight);

    auto mismatches = 0;

    for (auto y = 0; y < image.height(); ++y)
        for (auto x = 0; x < image.width(); ++x)
            if (!isEdgesPixel(image.at(x, y), x, y, width))
                ++mismatches;

    check(mismatches == 0);
}
} // namespace

auto tPaddedTexture = test("RowPadding/textureWithPaddedRowsReadsBack") = []
{ checkRoundTrip(paddedWidth); };

auto tUnpaddedTexture = test("RowPadding/textureWithUnpaddedRowsReadsBack") = []
{ checkRoundTrip(unpaddedWidth); };

auto tPaddedVolume = test("RowPadding/volumeWithPaddedRowsReadsBack") = []
{ checkVolumeRoundTrip(paddedWidth); };

auto tUnpaddedVolume = test("RowPadding/volumeWithUnpaddedRowsReadsBack") = []
{ checkVolumeRoundTrip(unpaddedWidth); };

auto tPaddedMipLevel = test("RowPadding/mipLevelWithPaddedRowsReadsBack") = []
{ checkMipLevelRoundTrip(paddedWidth); };

auto tUnpaddedMipLevel = test("RowPadding/mipLevelWithUnpaddedRowsReadsBack") = []
{ checkMipLevelRoundTrip(unpaddedWidth); };

auto tPaddedView = test("RowPadding/viewWithPaddedRowsRendersToAnImage") = []
{ checkRenderedView(paddedWidth); };

auto tUnpaddedView = test("RowPadding/viewWithUnpaddedRowsRendersToAnImage") = []
{ checkRenderedView(unpaddedWidth); };
} // namespace RowPaddingTests
