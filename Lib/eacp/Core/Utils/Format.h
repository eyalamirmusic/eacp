#pragma once

#include "Strings.h"

#include <array>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

namespace eacp::Strings
{
using FormatArg = std::variant<bool,
                               char,
                               long long,
                               unsigned long long,
                               float,
                               double,
                               std::string_view,
                               std::string,
                               const void*>;

template <typename T>
FormatArg toFormatArg(const T& value)
{
    using U = std::remove_cv_t<T>;

    if constexpr (std::is_same_v<U, bool> || std::is_same_v<U, char>)
        return value;
    else if constexpr (std::is_integral_v<U>)
    {
        if constexpr (std::is_signed_v<U>)
            return static_cast<long long>(value);
        else
            return static_cast<unsigned long long>(value);
    }
    else if constexpr (std::is_same_v<U, float>)
        return value;
    else if constexpr (std::is_floating_point_v<U>)
        return static_cast<double>(value);
    else if constexpr (std::is_null_pointer_v<U>)
        return static_cast<const void*>(nullptr);
    else if constexpr (std::is_convertible_v<const U&, std::string_view>)
        return std::string_view {value};
    else if constexpr (std::is_pointer_v<U>)
        return static_cast<const void*>(value);
    else
        return toString(value);
}

std::string vformat(std::string_view pattern, std::span<const FormatArg> args);

// std::format syntax, checked at run time: a malformed pattern or a spec that
// does not fit its argument returns an error string instead of throwing.
template <typename... Args>
std::string format(std::string_view pattern, const Args&... args)
{
    if constexpr (sizeof...(Args) == 0)
        return Strings::vformat(pattern, {});
    else
    {
        const auto packed =
            std::array<FormatArg, sizeof...(Args)> {toFormatArg(args)...};
        return Strings::vformat(pattern, packed);
    }
}

// The shortest "{:.Ng}" text (N from 6 to 9) that reads back as exactly value.
std::string shortestRoundTrip(float value);
} // namespace eacp::Strings
