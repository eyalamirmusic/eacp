#pragma once

#include "WebView.h"

namespace eacp::Graphics::detail
{
// Main thread only.
Vector<WebView*>& registeredWebViews();
void registerWebView(WebView* view);
void unregisterWebView(WebView* view);

double clampZoom(double level);

// A script from WebView/Resources, by file name. Throws if it is missing.
std::string embeddedScript(const std::string& fileName);

constexpr auto snapshotDeadline = Time::MS {5000};

// Runs the callback exactly once: with the platform's answer, or with an
// error at the deadline.
WebView::SnapshotCallback withSnapshotDeadline(WebView::SnapshotCallback callback,
                                               Time::MS deadline = snapshotDeadline);
} // namespace eacp::Graphics::detail
