#pragma once

#include <string>
#include <string_view>

namespace eacp::Graphics
{

enum class JsStringEscaping
{
    Standard,
    // Also escapes '<', '>' and '&', for use inside an HTML script element.
    HtmlSafe
};

// A double-quoted JS/JSON literal.
std::string jsStringLiteral(std::string_view value,
                            JsStringEscaping escaping = JsStringEscaping::Standard);

} // namespace eacp::Graphics
