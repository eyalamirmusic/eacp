#pragma once

namespace eacp::WebView::Test
{

// Call once at the top of main().
void installShutdownCrashGuard();

// The exit code to report if teardown crashes after the tests have run.
void markTestShutdown(int exitCode);

} // namespace eacp::WebView::Test
