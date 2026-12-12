eacp_add_webview_test(WebViewTodoTests
        APP     WebViewTodo
        SOURCES WebViewTodoTests.cpp)

# The app's STATIC lib already propagates Apps/WebView on its include
# path (so #include "WebViewTodo/App.h" works), so no extra
# target_include_directories needed.
