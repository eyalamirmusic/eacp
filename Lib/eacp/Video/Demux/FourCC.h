#pragma once

#include <cstdint>

namespace eacp::Video::Mp4
{
consteval std::uint32_t fourcc(const char (&tag)[5])
{
    auto byte = [](char c) { return std::uint32_t {static_cast<std::uint8_t>(c)}; };

    return byte(tag[0]) << 24 | byte(tag[1]) << 16 | byte(tag[2]) << 8
           | byte(tag[3]);
}
} // namespace eacp::Video::Mp4
