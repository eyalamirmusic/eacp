#pragma once

#include "../Common.h"
#include "CoverageAtlas.h"
#include "GradientRamps.h"
#include "ShapeBatch.h"

#include <eacp/GPU/Frame/Frame.h>
#include <eacp/Text/TextRenderer.h>

#include <optional>

namespace eacp::UI
{
// Shapes and text drawn straight into a pass from a render(Frame&) with no
// component tree under it -- a plain GPUView's, or a GPUComponent's: a
// ShapeBatch with its atlas and ramps, and a TextRenderer, kept across frames
// and sized to each one.
//
//     void render(GPU::Frame& frame) override
//     {
//         auto pass = frame.beginPass({background});
//
//         if (!canvas.begin(frame, pass))
//             return;
//
//         canvas.shapes().fillCircle(centre, 20.f, colour);
//         canvas.text().draw("hello", {10.f, 20.f}, labelColour);
//         canvas.end();
//     }
//
// Text lands on top of every shape of the frame, being flushed after them. The
// batch is built on the first frame rather than here, since building it
// compiles its pipelines on the device.
class ImmediateCanvas
{
public:
    using AffineTransform = ShapeBatch::AffineTransform;

    // sampleCount is the pass's, the view's setSampleCount; textPointSize is
    // the size text() draws in when given no font.
    explicit ImmediateCanvas(float textPointSize = 13.f, int sampleCountToUse = 1);

    // Sizes shapes and text to the frame and begins both on the pass, every
    // shape drawn through `view` (see ShapeBatch::begin). False, beginning
    // nothing, for a frame with no area -- a minimised window -- whose pass is
    // then only what beginPass cleared it to.
    bool begin(GPU::Frame& frame,
               GPU::RenderPass& passToUse,
               const AffineTransform& view = {});

    // Draws what is queued, shapes then text. Does nothing after a begin()
    // that returned false.
    void end();

    // Both are for use between begin() and end(); text() also measures
    // outside them.
    ShapeBatch& shapes();
    Text::TextRenderer& text();

private:
    CoverageAtlas atlas;
    GradientRamps ramps;
    std::optional<ShapeBatch> batch;
    Text::TextRenderer textRenderer;
    int sampleCount = 1;
    GPU::RenderPass* pass = nullptr;
};
} // namespace eacp::UI
