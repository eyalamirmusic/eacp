#include "TemporalUpscaleKernels.h"

#include "../Device/Device.h"

namespace eacp::GPU::TemporalUpscale
{
namespace
{
constexpr auto gaussianSharpness = 2.29f;
constexpr auto varianceClip = 1.25f;
constexpr auto maxHistoryWeight = 4.f;
constexpr auto wideEstimateWeight = 0.05f;
constexpr auto thinHistoryWideWeight = 2.f;

Float3 toYCoCg(const Float3& rgb)
{
    auto r = rgb.x();
    auto g = rgb.y();
    auto b = rgb.z();
    return float3(r * 0.25f + g * 0.5f + b * 0.25f,
                  r * 0.5f - b * 0.5f,
                  g * 0.5f - r * 0.25f - b * 0.25f);
}

Float3 fromYCoCg(const Float3& ycocg)
{
    auto y = ycocg.x();
    auto co = ycocg.y();
    auto cg = ycocg.z();
    return float3(y + co - cg, y + cg, y - co - cg);
}

Float luma(const Float3& rgb)
{
    return rgb.x() * 0.25f + rgb.y() * 0.5f + rgb.z() * 0.25f;
}

Float gaussian(const Float2& offset)
{
    return exp(dot(offset, offset) * -gaussianSharpness);
}

// Catmull-Rom over 4x4 texels in five bilinear taps (the corners dropped).
Float3
    sampleCatmullRom(const Texture2D& texture, const Float2& uv, const Float2& size)
{
    auto position = uv * size;
    auto centre = floor(position - 0.5f) + 0.5f;
    auto f = position - centre;

    auto w0 = f * (f * (1.f - 0.5f * f) - 0.5f);
    auto w1 = f * f * (f * 1.5f - 2.5f) + 1.f;
    auto w2 = f * (f * (2.f - 1.5f * f) + 0.5f);
    auto w3 = f * f * (f * 0.5f - 0.5f);

    auto w12 = w1 + w2;
    auto texel = 1.f / size;
    auto at0 = (centre - 1.f) * texel;
    auto at3 = (centre + 2.f) * texel;
    auto at12 = (centre + w2 / w12) * texel;

    auto tap = [&](const Float& x, const Float& y, const Float& weight)
    { return sampleLevel(texture, float2(x, y), 0.f).xyz() * weight; };

    auto top = w12.x() * w0.y();
    auto left = w0.x() * w12.y();
    auto middle = w12.x() * w12.y();
    auto right = w3.x() * w12.y();
    auto bottom = w12.x() * w3.y();

    auto sum = tap(at12.x(), at0.y(), top) + tap(at0.x(), at12.y(), left)
               + tap(at12.x(), at12.y(), middle) + tap(at3.x(), at12.y(), right)
               + tap(at12.x(), at3.y(), bottom);

    return max(sum / (top + left + middle + right + bottom), 0.f);
}

Float3 clipToBox(const Float3& value, const Float3& low, const Float3& high)
{
    auto centre = (low + high) * 0.5f;
    auto extent = (high - low) * 0.5f + 0.0001f;
    auto offset = value - centre;
    auto units = abs(offset / extent);
    auto furthest = max(units.x(), max(units.y(), units.z()));
    return select(furthest > 1.f, centre + offset / furthest, value);
}
} // namespace

Resolve::Resolve()
{
    colour.sampling = {TextureFilter::Nearest, TextureAddressMode::Clamp};
    motion.sampling = {TextureFilter::Nearest, TextureAddressMode::Clamp};
    history.sampling = {TextureFilter::Linear, TextureAddressMode::Clamp};
    compile();
}

void Resolve::define()
{
    auto p = threadPosition();
    auto pixel = float2(toFloat(p.x), toFloat(p.y)) + 0.5f;
    auto outputUv = pixel / outputSize;
    auto inputPosition = outputUv * inputSize;
    auto inputToOutput = outputSize / inputSize;
    auto nearest = floor(inputPosition + jitter);
    auto lastTexel = inputSize - 1.f;
    auto unexposed = 1.f / preExposure;

    auto colourSum = Float3 {};
    auto weightSum = Float {};
    auto nearSum = Float3 {};
    auto nearWeightSum = Float {};
    auto nearness = Float {};
    auto low = Float3 {};
    auto high = Float3 {};
    auto moment1 = Float3 {};
    auto moment2 = Float3 {};
    auto closestKey = Float {};
    auto closestTexel = Float2 {};
    auto first = true;

    for (auto dy = -1; dy <= 1; ++dy)
    {
        for (auto dx = -1; dx <= 1; ++dx)
        {
            auto offset = float2(constant((float) dx), (float) dy);
            auto unclamped = nearest + offset;
            auto texel = clamp(unclamped, 0.f, lastTexel);
            auto coordinates = toInt(texel);

            auto rgb = load(colour, coordinates, 0).xyz() * unexposed;
            auto key = load(depth, coordinates, 0) * depthSign;

            auto fromCentre = unclamped + 0.5f - jitter - inputPosition;
            auto toneWeight = 1.f / (luma(rgb) + 1.f);
            auto weight = gaussian(fromCentre) * toneWeight;
            auto closeness = gaussian(fromCentre * inputToOutput);
            auto nearWeight = closeness * toneWeight;
            auto ycocg = toYCoCg(rgb);

            if (first)
            {
                colourSum = rgb * weight;
                weightSum = weight;
                nearSum = rgb * nearWeight;
                nearWeightSum = nearWeight;
                nearness = closeness;
                low = ycocg;
                high = ycocg;
                moment1 = ycocg;
                moment2 = ycocg * ycocg;
                closestKey = key;
                closestTexel = texel;
                first = false;
                continue;
            }

            colourSum = colourSum + rgb * weight;
            weightSum = weightSum + weight;
            nearSum = nearSum + rgb * nearWeight;
            nearWeightSum = nearWeightSum + nearWeight;
            nearness = nearness + closeness;
            low = min(low, ycocg);
            high = max(high, ycocg);
            moment1 = moment1 + ycocg;
            moment2 = moment2 + ycocg * ycocg;

            auto closer = key < closestKey;
            closestTexel = select(closer, texel, closestTexel);
            closestKey = select(closer, key, closestKey);
        }
    }

    auto wide = colourSum / max(weightSum, 0.0001f);
    auto sharp = nearSum / max(nearWeightSum, 0.0001f);

    auto mean = moment1 / 9.f;
    auto deviation = sqrt(max(moment2 / 9.f - mean * mean, 0.f));
    auto boxLow = max(low, mean - deviation * varianceClip);
    auto boxHigh = min(high, mean + deviation * varianceClip);

    auto movement = load(motion, toInt(closestTexel), 0).xy() * motionScale;
    auto previousUv = outputUv + movement;
    auto fromMiddle = abs(previousUv - 0.5f);
    auto onScreen = max(fromMiddle.x(), fromMiddle.y()) <= 0.5f;

    auto usable = onScreen && historyWeight > 0.5f;
    auto reprojected = sampleCatmullRom(history, previousUv, outputSize);
    auto clipped = fromYCoCg(clipToBox(toYCoCg(reprojected), boxLow, boxHigh));
    auto previous = select(usable, clipped, wide);

    auto previousWeight = sampleLevel(history, previousUv, 0.f).w();
    auto accumulated =
        select(usable, clamp(previousWeight, 0.f, maxHistoryWeight), 0.f);

    auto thinness = 1.f - accumulated / maxHistoryWeight;
    auto wideWeight = wideEstimateWeight + thinHistoryWideWeight * thinness;
    auto currentWeight = nearness + wideWeight;
    auto current = (wide * wideWeight + sharp * nearness) / currentWeight;

    auto resolved = (previous * accumulated + current * currentWeight)
                    / (accumulated + currentWeight);

    auto at = uint2(p.x, p.y);
    write(nextHistory, at, float4(resolved, accumulated + currentWeight));
    write(output, at, float4(resolved * preExposure, 1.f));
}

void Kernels::prepareOnce(Device& device)
{
    if (prepared)
        return;

    prepared = true;
    resolve.prepare(device);
}

bool Kernels::isValid() const
{
    return resolve.isValid();
}
} // namespace eacp::GPU::TemporalUpscale
