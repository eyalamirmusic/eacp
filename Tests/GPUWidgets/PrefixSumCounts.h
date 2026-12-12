#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <cstdint>

// Counts for a prefix sum with a shape to them, so a scan that lost an element
// is a different number rather than the same one.
inline eacp::Vector<std::uint32_t> countsOfLength(int count)
{
    auto values = eacp::Vector<std::uint32_t> {};

    for (auto i = 0; i < count; ++i)
        values.add((std::uint32_t) ((i * 7 + (i % 13)) % 31));

    return values;
}
