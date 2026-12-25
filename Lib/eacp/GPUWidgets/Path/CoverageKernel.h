#pragma once

#include "../Common.h"

#include <eacp/Core/Utils/ReleasableShared.h>
#include <eacp/Core/Utils/Singleton.h>
#include <eacp/GPU/Codegen/Codegen.h>
#include <eacp/Graphics/Graphics/SharedDevices.h>

#include <optional>

namespace eacp::GPUWidgets
{
constexpr float backdropFixedScale = float(1 << 20);

// R8Unorm where the device can compute-write it, else RGBA8Unorm; readers sample
// the first channel.
GPU::TextureFormat coverageFormat();

// Built on first use, on the shared Device. Keep the reference only while
// encoding, never across Graphics::releaseSharedDevices.
template <typename Kernel>
Kernel& sharedKernel()
{
    struct Prepared
    {
        Prepared() { kernel.prepare(); }

        Kernel kernel;
    };

#if defined(_WIN32)
    using Holder = ReleasableShared<Prepared>;

    return Singleton::getImmortal<Holder>()
        .get(
            [](std::optional<Prepared>& prepared)
            {
                prepared.emplace();

                [[maybe_unused]] static const auto listening =
                    (Graphics::addSharedDevicesReleaseListener(
                         [] { Singleton::getImmortal<Holder>().release(); }),
                     true);
            })
        .kernel;
#else
    static auto prepared = Prepared {};
    return prepared.kernel;
#endif
}

struct PathIndexedKernel : GPU::ComputeProgram
{
    static constexpr int tileSize = 16;
    static constexpr int recordFloats = 8;

    // The last path whose run in pathStarts starts at or before item.
    GPU::UInt pathAt(const GPU::UInt& item);

    // (cellBase, width, height, tileBase)
    GPU::Float4 recordShape(const GPU::UInt& path);

    // (evenOdd, originX, originY, unused)
    GPU::Float4 recordPlace(const GPU::UInt& path);

    static GPU::UInt tilesWideOf(const GPU::UInt& width);

    // One start per path, then the total.
    GPU::Uniform<GPU::InputBuffer> pathStarts;

    GPU::Uniform<GPU::InputBuffer> records;

    // Excludes the total at the end of pathStarts.
    GPU::Uniform<GPU::Int> pathCount;

private:
    static GPU::UInt recordAt(const GPU::UInt& path);
};

struct CoverageKernel final : PathIndexedKernel
{
    static constexpr int blockSize = GPU::ComputeProgram::groupSize2D;

    CoverageKernel();

    void define() override;

    GPU::Float coverageAt(const GPU::UInt& pixelX,
                          const GPU::UInt& pixelY,
                          const GPU::UInt& tileBase,
                          const GPU::UInt& cellBase,
                          const GPU::UInt& height,
                          const GPU::UInt& tilesWide,
                          const GPU::Float& evenOdd);

    GPU::Float cellAt(const GPU::UInt& index);

    // The mean of clamp(x, 0, 1) as x runs from one end to the other.
    GPU::Float meanClampedX(const GPU::Float& from, const GPU::Float& to);

    // (x0, y0, x1, y1) per segment, grouped by tile, in coverage pixels.
    GPU::Uniform<GPU::InputBuffer> tileSegments;

    // One start per tile, then the total.
    GPU::Uniform<GPU::AtomicBuffer> tileOffsets;

    // Fixed-point winding entering each tile column, per pixel row, column-major.
    GPU::Uniform<GPU::AtomicBuffer> cells;

    GPU::Uniform<GPU::WritableTexture2D> coverage;

    GPU::Uniform<GPU::UInt> gridColumns;

    EACP_SHADER(tileSegments,
                tileOffsets,
                cells,
                records,
                pathStarts,
                coverage,
                gridColumns,
                pathCount)
};
} // namespace eacp::GPUWidgets
