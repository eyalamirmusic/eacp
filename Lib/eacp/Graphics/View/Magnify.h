#pragma once

namespace eacp::Graphics
{

constexpr float minimumMagnifyScale = 0.01f;

float magnifyScaleFromMagnification(double magnification);

float magnifyScaleBetweenDistances(double previous, double current);

} // namespace eacp::Graphics
