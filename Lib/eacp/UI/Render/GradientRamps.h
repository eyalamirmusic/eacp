#pragma once

#include "Gradient.h"

#include <eacp/GPU/Texture/Texture.h>

#include <cstdint>
#include <optional>

namespace eacp::UI
{
// One texture holding a row of colours per distinct stop list. Rows are never
// rewritten, so committing mid-pass is safe.
class GradientRamps
{
public:
    // The v to sample at; negative for a gradient with no stops or no row left.
    // Cheap after the first call, so call it per shape per frame.
    float rowFor(const Gradient& gradient);

    struct Options
    {
        // At least one; fixed for the texture's lifetime.
        int maxRows = 256;
    };

    GradientRamps();
    explicit GradientRamps(Options options);

    // Uploads the rows baked since the last call; before the draw that samples
    // them.
    void commit();

    const GPU::Texture& getTexture() const;

    int getRowCount() const;
    int getMaxRows() const;

    // Gradients with no row left, drawn in their flat colour.
    int getDroppedCount() const;

    static constexpr int rampWidth = 256;

private:
    struct Row
    {
        Vector<GradientStop> stops;
        std::uint64_t key = 0;
    };

    void bake(const Row& source, int row);
    float vForRow(int row) const;

    const int maxRows;

    std::optional<GPU::Texture> texture;

    Vector<Row> rows;
    int uploadedRows = 0;

    // Row-major RGBA.
    Vector<std::uint8_t> pixels;

    int dropped = 0;
};
} // namespace eacp::UI
