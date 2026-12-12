#pragma once

#include <eacp/Core/Maths/Maths.h>
#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/Text/Text.h>
#include <eacp/Text/Utf8.h>
#include <NanoTest/NanoTest.h>

#include <initializer_list>
#include <string>
#include <string_view>

inline constexpr char32_t grinningFace = 0x1F600;
inline constexpr char32_t regionalIndicatorA = 0x1F1E6;
inline constexpr char32_t heavyBlackHeart = 0x2764;
inline constexpr char32_t copyrightSign = 0x00A9;

inline std::string utf8Of(std::initializer_list<char32_t> codepoints)
{
    auto text = std::string {};

    for (const auto codepoint: codepoints)
    {
        char encoded[4] = {};

        text.append(encoded,
                    (std::size_t) eacp::Text::encodeUtf8(codepoint, encoded));
    }

    return text;
}

// The platform has the family itself, not a substitute for it.
inline bool hasFamily(const eacp::Text::GlyphRasterizer& rasterizer,
                      std::string_view family)
{
    return rasterizer.isValid()
           && eacp::Strings::equalsCaseInsensitive(rasterizer.resolvedFamily(),
                                                   family);
}

// hasFamily, failing the test when EACP_REQUIRE_FONTS=1 says the family has to
// be there, so a missing font cannot pass by skipping what it was for.
inline bool resolvesFamily(const eacp::Text::GlyphRasterizer& rasterizer,
                           std::string_view family,
                           std::string_view exercised)
{
    const auto resolved = hasFamily(rasterizer, family);

    nano::check(resolved || !eacp::getEnvFlag("EACP_REQUIRE_FONTS"),
                eacp::Strings::concat(
                    "EACP_REQUIRE_FONTS=1 but the family this test needs did not "
                    "resolve, so the ",
                    exercised,
                    " was never exercised"));

    return resolved;
}
