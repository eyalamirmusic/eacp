#include "Common.h"

#include <eacp/GPU/Windows/D3D12Context.h>

using namespace nano;
using namespace eacp::GPU;

namespace TextureCopyBufferTests
{
constexpr UINT rowPitch = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
constexpr UINT narrowRowTexels = 32;
constexpr UINT rowsPerImage = 32;
constexpr UINT volumeDepth = 4;
constexpr UINT64 placementOffset = D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT;

D3D12_PLACED_SUBRESOURCE_FOOTPRINT makeNarrowFootprint(UINT depth, UINT64 offset)
{
    auto footprint = D3D12_PLACED_SUBRESOURCE_FOOTPRINT {};
    footprint.Offset = offset;
    footprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    footprint.Footprint.Width = narrowRowTexels;
    footprint.Footprint.Height = rowsPerImage;
    footprint.Footprint.Depth = depth;
    footprint.Footprint.RowPitch = rowPitch;
    return footprint;
}

auto tCoversTheLastRow =
    test("TextureCopyBuffer/coversTheLastRowAtTheFullPitch") = []
{
    const auto footprint = makeNarrowFootprint(1, 0);

    check(calculateBufferBytesForTextureCopy(footprint, rowsPerImage)
          == UINT64 {rowPitch} * rowsPerImage);
};

auto tCoversEveryImage =
    test("TextureCopyBuffer/coversEveryImageOfAVolumeFromItsOffset") = []
{
    const auto footprint = makeNarrowFootprint(volumeDepth, placementOffset);

    check(calculateBufferBytesForTextureCopy(footprint, rowsPerImage)
          == placementOffset + UINT64 {rowPitch} * rowsPerImage * volumeDepth);
};
} // namespace TextureCopyBufferTests
