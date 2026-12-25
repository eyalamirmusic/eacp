#pragma once

#include <eacp/Core/Threads/RealtimeHandOff.h>

#include <cstdint>
#include <cstring>

namespace HandOffBlocks
{
using namespace eacp;
using namespace eacp::Threads;

constexpr auto untouched = -1;

inline Span<const std::uint8_t> bytesOf(const int& value)
{
    return {reinterpret_cast<const std::uint8_t*>(&value), int {sizeof(value)}};
}

inline Span<std::uint8_t> writableBytesOf(int& value)
{
    return {reinterpret_cast<std::uint8_t*>(&value), int {sizeof(value)}};
}

inline int intFrom(Span<const std::uint8_t> bytes)
{
    auto value = 0;
    std::memcpy(&value, bytes.data(), sizeof(value));
    return value;
}

inline void writeInt(Span<std::uint8_t> bytes, int value)
{
    std::memcpy(bytes.data(), &value, sizeof(value));
}

// The fallback answers minus the input times the parameter.
inline RealtimeHandOffOptions oneIntBlocks()
{
    auto options = RealtimeHandOffOptions {};
    options.inputBytes = sizeof(int);
    options.outputBytes = sizeof(int);
    options.parameterBytes = sizeof(int);
    options.fallback = [](const HandOffBlock& block)
    { writeInt(block.output, -intFrom(block.input) * intFrom(block.parameters)); };

    return options;
}

struct Answer
{
    HandOffResult result = HandOffResult::Missed;
    int output = untouched;
};

inline Answer trade(RealtimeHandOff& handOff, int input, int parameter = 1)
{
    auto answer = Answer {};
    answer.result = handOff.exchange(
        bytesOf(input), bytesOf(parameter), writableBytesOf(answer.output));

    return answer;
}

inline bool isFresh(const Answer& answer, int output)
{
    return answer.result == HandOffResult::Fresh && answer.output == output;
}

inline bool isMiss(const Answer& answer, int output)
{
    return answer.result == HandOffResult::Missed && answer.output == output;
}
} // namespace HandOffBlocks
