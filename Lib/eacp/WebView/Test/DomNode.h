#pragma once

#include "../Common.h"

#include <map>

namespace eacp::WebView::Test
{

// A copy of an element and its subtree; it does not follow later DOM changes.
struct DomNode
{
    const std::string& tag() const;
    const std::string& text() const;

    std::optional<std::string> attr(std::string_view name) const;
    bool hasAttr(std::string_view name) const;

    Vector<std::string> classes() const;
    bool hasClass(std::string_view className) const;

    // Descendants only. Selectors: tag, .class, #id, [attr], [attr=value], *
    // and the descendant combinator. find() throws when nothing matches.
    DomNode find(std::string_view selector) const;
    std::optional<DomNode> tryFind(std::string_view selector) const;
    Vector<DomNode> findAll(std::string_view selector) const;

    // Lower case.
    std::string tagName;
    std::map<std::string, std::string> attributes;

    // Trimmed, including descendants' text.
    std::string textContent;
    std::string value;
    bool checked = false;
    Vector<DomNode> children;

    MIRO_REFLECT(tagName, attributes, textContent, value, checked, children)
};

} // namespace eacp::WebView::Test
