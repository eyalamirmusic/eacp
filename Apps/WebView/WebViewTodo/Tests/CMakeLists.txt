eacp_add_webview_test(WebViewTodoTests
        APP     WebViewTodo
        SOURCES WebViewTodoTests.cpp)

if (TARGET WebViewTodoTests)
    res_embed_add(WebViewTodoTests
            FILES     Scripts/one-plus-two.js
                      Scripts/throw-error.js
                      Scripts/wrap-value.js
            NAMESPACE WebViewTodoTestScripts
            CATEGORY  WebViewTodoTests)
endif ()

# The app's STATIC lib already propagates Apps/WebView on its include
# path (so #include "WebViewTodo/App.h" works), so no extra
# target_include_directories needed.
