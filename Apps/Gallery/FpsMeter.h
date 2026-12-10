#pragma once

namespace eacp::Gallery
{
// The display rate, exponentially smoothed so a readout of it is readable
// rather than flickering with every refresh. Fed each frame's delta.
class FpsMeter
{
public:
    void update(double delta)
    {
        if (delta <= 0.0)
            return;

        auto instant = 1.0 / delta;
        smoothed = smoothed > 0.0 ? smoothed * 0.9 + instant * 0.1 : instant;
    }

    double fps() const { return smoothed; }

private:
    double smoothed = 0.0;
};
} // namespace eacp::Gallery
