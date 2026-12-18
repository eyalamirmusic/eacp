#pragma once

#include "WebView.h"

#include <set>

namespace eacp::Graphics::detail
{
// Lower-case "scheme://host[:port]" without a default port; empty for an
// opaque origin such as about:blank or data:.
std::string originOf(std::string_view url);
std::string makeOrigin(std::string_view scheme, std::string_view host, int port);

class MessageOriginPolicy
{
public:
    MessageOriginPolicy() = default;
    explicit MessageOriginPolicy(const WebView::Options& options);

    // For loadHTML without a base URL.
    void trustInlineDocument();

    MessageOriginPolicy forPopup() const;

    // `isInlineDocument`: the sender is the top-level about:blank document.
    bool allows(std::string_view origin, bool isInlineDocument) const;

    // allows(), logging the first refusal of each origin.
    bool admit(std::string_view origin, bool isInlineDocument);

private:
    bool isOwnScheme(std::string_view origin) const;

    bool trustsEveryOrigin = false;
    bool servesInlineDocument = false;
    Vector<std::string> ownSchemes;
    Vector<std::string> listedOrigins;
    std::set<std::string, std::less<>> reportedOrigins;
};
} // namespace eacp::Graphics::detail
