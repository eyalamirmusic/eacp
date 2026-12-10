#pragma once

#include <eacp/UI/UI.h>

namespace eacp::Gallery
{
// A dark panel with a red box across it at `phase` (0 at the left wall, 1 at
// the right): visible motion for a recording to capture.
struct SlidingBox final : UI::Component
{
    void paint(UI::Graphics& g) override;

    double phase = 0.0;
};
} // namespace eacp::Gallery
