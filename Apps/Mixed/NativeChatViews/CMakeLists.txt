add_executable(NativeChatViews Main.cpp BubbleCanvas.cpp LayoutTiming.cpp)
target_link_libraries(NativeChatViews PRIVATE eacp-gpu eacp-webview)

# web/ is plain static files with no build step, embedded as-is and served on
# the WebView's embedded scheme (embeddedOptions("ChatPage")).
res_embed_add(NativeChatViews
        DIRECTORY      ${CMAKE_CURRENT_SOURCE_DIR}/web
        BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/web
        NAMESPACE      ChatPage
        CATEGORY       ChatPage)

set(BUNDLE_ID "com.eacp.nativechatviews")

set_target_properties(NativeChatViews PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_BUNDLE_NAME "Native Chat Views"
        MACOSX_BUNDLE_GUI_IDENTIFIER ${BUNDLE_ID}
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER ${BUNDLE_ID})

eacp_set_gui_subsystem(NativeChatViews)
set_default_target_setting(NativeChatViews)
