#pragma once

#include <ResEmbed/ResEmbed.h>

#include <string>

namespace eacp::Gallery
{
// The embedded `category`'s page.html, which leaves its body open, followed by
// its page.js as the body's last script.
inline std::string webPage(const std::string& category)
{
    auto html = ResEmbed::get("page.html", category).toString();
    auto script = ResEmbed::get("page.js", category).toString();
    return html + "<script>\n" + script + "</script>\n";
}
} // namespace eacp::Gallery
