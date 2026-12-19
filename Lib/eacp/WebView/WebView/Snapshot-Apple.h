#pragma once

#include "WebView.h"

@class WKWebView;

namespace eacp::Graphics::detail
{
// Calls `callback` on the main thread with PNG bytes or an error.
void takeAppleSnapshot(WKWebView* webView, WebView::SnapshotCallback callback);
} // namespace eacp::Graphics::detail
