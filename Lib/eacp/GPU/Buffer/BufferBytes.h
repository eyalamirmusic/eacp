#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <cassert>
#include <cstdint>
#include <cstring>

namespace eacp::GPU
{
// Copies all of source to the start of destination, which must hold it.
inline void copyBytes(Span<std::uint8_t> destination,
                      Span<const std::uint8_t> source)
{
    assert(source.getSize() <= destination.getSize());

    if (!source.empty())
        std::memcpy(destination.data(), source.data(), source.getSize());
}
} // namespace eacp::GPU
