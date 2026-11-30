#pragma once

#include <string>
#include <string_view>

namespace eacp::Graphics
{

enum class JsStringEscaping
{
    Standard,
    // '<', '>' and '&' written as \u escapes too, so the literal can sit
    // inside an HTML script element.
    HtmlSafe
};

// Escapes a string as a double-quoted JS/JSON literal so it can be
// injected safely into evaluated script. Shared by the bridge wiring
// (Bridge.cpp), the platform WebView glue (WebView-Shared.cpp) and AppDriver.
std::string jsStringLiteral(std::string_view value,
                            JsStringEscaping escaping = JsStringEscaping::Standard);

} // namespace eacp::Graphics
