#pragma once

#include <eacp/Core/Utils/Common.h>

#include <cstdint>

namespace eacp::Video
{
// Planar 4:2:0, BT.709 limited range, rows tightly packed. An odd size rounds the
// chroma planes up.
struct I420Frame
{
    I420Frame() = default;
    I420Frame(int widthToUse, int heightToUse);

    constexpr int chromaWidth() const { return (width + 1) / 2; }
    constexpr int chromaHeight() const { return (height + 1) / 2; }

    int width = 0;
    int height = 0;
    Vector<std::uint8_t> luma;
    Vector<std::uint8_t> cb;
    Vector<std::uint8_t> cr;
};

// Fills the whole frame from at least as many source pixels; alpha is ignored.
void convertBgraToI420(const std::uint8_t* bgra, int bytesPerRow, I420Frame& frame);
} // namespace eacp::Video
