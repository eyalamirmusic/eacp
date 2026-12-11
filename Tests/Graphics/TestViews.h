#pragma once

#include "Common.h"

namespace eacp::Graphics
{
// A content view that counts the one thing a scale change tells it.
struct ScaleCountingView : View
{
    void backingScaleChanged() override { ++scaleChanges; }

    int scaleChanges = 0;
};
} // namespace eacp::Graphics
