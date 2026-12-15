#pragma once

#include <eacp/Core/Maths/Maths.h>
#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/ThreadPool.h>
#include <eacp/Graphics/Image/Image.h>
#include <eacp/Vision/HandPose.h>
#include <NanoTest/NanoTest.h>

#include <algorithm>

using namespace nano;
using namespace eacp;
using namespace eacp::Vision;

inline bool pointEquals(Graphics::Point point, float x, float y)
{
    constexpr auto tolerance = 0.0001f;

    return Maths::nearlyEqual(point.x, x, tolerance)
           && Maths::nearlyEqual(point.y, y, tolerance);
}

// A mid-grey image: nothing in it for a detector to find.
inline Graphics::Image makeBlankImage(int width, int height)
{
    auto pixels = Graphics::ImageData {};
    pixels.resize(width * height * 4);
    std::ranges::fill(pixels, (std::uint8_t) 128);

    return {width, height, std::move(pixels)};
}
